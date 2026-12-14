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
// Source: go/x2/x2cli/x2cli.go
//

// Package x2cli is the x2cli library of the Go client: the protocol logic of
// an x2 client, with no socket, clock or goroutine of its own.
//
// The x2cli library takes calls and makes outputs.  The calls are the app's
// requests (Start, Open, CloseOpen, Fetch, FetchAbort, Publish, PublishAck,
// Sync, CloseStream, Send, ReadPause, Leave), the loop's reports (Dialed, Lost,
// BadFrame, Tick) and each gateway frame the loop reads (Frame).  The outputs
// are the frames for the gateway, the orders to the loop (Dial, Hangup) and the
// events for the app, the UA messages of the generated codec.  The loop takes
// the outputs after each call (Take), in the order the x2cli library made them.
// A request that the x2cli library will not carry returns its refusal, and
// stays with the app.
//
// # What it is built from
//
// The behavior is lib_x2cli's.  The calls, the UA messages and the rules across
// them are the x2cli contract, txt/x2/x2cli.md, at the revision that Contract
// states.  Each function that takes a gateway frame names the action it
// implements (CConnect, CAuth, CError, COpenResp, CEnd, CClose, CAck, CSync,
// CTxn, CGap, CPubcredit), and so do the app's writer steps (WPublish, WSync,
// WClose) and the loss of a connection (Lose).
//
// The app picks every request id, and the x2cli library copies it onto the
// wire and into every event that answers it.  Its own requests, the reopens and
// the closes, take ids under Config.ProcId that count up from 2^40.  The app
// numbers its records: a Publish carries the seqno of its first record.  The
// x2cli library keeps no copy of a record it sent.  After a lost connection it
// opens every held stream again, and the app replays from the eof in
// UAOpenedMsg.
//
// # The connection and its logins
//
// Start makes the x2cli library order a dial (OutDial).  Once the loop reports
// the connection up (Dialed), the x2cli library connects (UGConnectMsg) and
// logs in (UGAuthMsg).  After the login it tells the app (UAAuthOkMsg) and
// restates what the last connection took with it: the opens the gateway never
// ended, then a reopen of every held stream.  A lost connection (Lost,
// BadFrame, or the x2cli library's own hangup for silence) spends from the
// retry budget, and the x2cli library orders a dial of the next gateway of the
// rotation.
//
// A gateway frame that names nothing outstanding ends the x2cli library with a
// protocol error (UAEndedMsg, reason Protocol_error).  An error under a request
// id of proc 0 names no request: the app hears it, and the x2cli library goes
// on.

package x2cli

import (
	"container/list"
	"encoding/binary"
	"fmt"
	"sort"

	"algox2/go/gen/algo"
	"algox2/go/gen/ams"
	"algox2/go/gen/lib_x2prot"
	"algox2/go/gen/x2"
)

// Contract is the revision of the x2cli contract, txt/x2/x2cli.md, that this
// x2cli library keeps.
const Contract = 10

// Check makes every x2cli library made after it is set check, after each
// call, that no stream its tidy or its settle skipped was due one, and panic
// when one was.  A test sets it before it makes one.
var Check bool

// Refusal is the answer of the x2cli library to a request it will not carry,
// x2.Refusal of the generated codec.  Why is one of the x2.Refusal_why_
// constants.  Seq is the first record of a Publish that did not go out: the
// publish's own seqno when it is refused whole, and 0 for every other request.
// The records of a Publish before Seq went out.
type Refusal x2.Refusal

// Error says why the request was refused.
func (r *Refusal) Error() string {
	return fmt.Sprintf("x2cli: request refused, why %d (%s), seq %d", r.Why, x2.Refusal_why_Print(r.Why), r.Seq)
}

// The phases of the x2cli library.
const (
	phIdle    = iota // before Start
	phWait           // between dials: the next gateway's backoff has not passed
	phDialing        // a dial is ordered, and its answer has not come
	phConnect        // connected, and the connect is not answered
	phAuth           // the login is not answered
	phUp             // logged in
	phEnded          // ended for good
)

// The heartbeat timing, fixed by the contract.
const (
	hbBeatNs    = uint64(1e9)  // a heartbeat goes out once a second
	hbSilenceNs = uint64(10e9) // a connection silent this long is hung up until the gateway grants a deadline
	tickGapNs   = uint64(2e9)  // a tick this long after the last one restarts the silence count
)

// CliIdBase is the first value of the x2cli library's own request ids, 2^40.
// The app keeps the values of its ids below it.
const CliIdBase = uint64(1) << 40

// laneNone and streamNone are the values of a stream id's lane and stream axes
// when the axis is absent.
const (
	laneNone   = 0x3ff
	streamNone = 0x3ffffffffff
)

// liveTail is the end_seq of a fetch that reads the live tail and never ends.
const liveTail = ^uint64(0)

// openReq is one open the app made (Open).  The gateway answers each stream it
// selects and ends the open with GUEndRequestMsg.  An open the gateway has not
// ended when the connection drops is sent again after the next login.
type openReq struct {
	id      x2.RequestId
	mode    uint8 // x2 Openmode
	replica uint8
	name    []byte
	ended   bool      // the gateway ended it
	out     bool      // sent on the current connection, and its end has not come
	closing bool      // the app ended it (CloseOpen) before the gateway did
	streams []*stream // the streams it holds: every stream it answered
	seen    []*stream // every stream it answered, held or not; its release is the app's act on each
	relAt   uint64    // the act count at its release, for a stream it answers after the release
}

// stream is one held stream: a stream, partition or lane that one or more opens
// answered.  The gateway holds a stream per session, with one read role and one
// write role, so the x2cli library keeps one row per stream with every open
// that holds it and the roles it holds, live or to be reopened.  The row
// carries the writer's state of the model (the sync and close owed) and
// whatever the app asked for while the stream was not open on the connection.
type stream struct {
	key      x2.StreamId // the id UAOpenedMsg gave the app
	handle   x2.StreamId // the write handle, or a read answer's id while no write role is open
	name     []byte      // the stream as the gateway resolved it
	holders  []*openReq  // every open that holds it, in the order they answered
	held     bool        // the x2cli library holds it; false once forgotten
	write    bool        // the x2cli library holds the write role, live or to be reopened
	read     bool        // the x2cli library holds the read role, live or to be reopened
	wset     bool        // wmode and wreplica are set
	wmode    uint8       // mode of the first answer that granted the write role
	wreplica uint8       // its replica
	wopen    bool        // the write role is open on the current connection
	ropen    bool        // the read role is open on the current connection
	nreopen  int         // the reopens of it that are not answered yet
	next     uint64      // the write role's next position: the eof of the answer that granted it, past every record published since

	syncOwed  bool   // the app's sync is not answered yet
	syncSent  bool   // that sync went out on the current connection
	closeOwed bool   // the app's close is not answered yet; it holds the stream through every role the x2cli library holds
	closeSent bool   // that close went out on the current connection
	gwOpen    bool   // the gateway holds the stream open for the session on this connection: an answer for it came, and no close of it was answered
	gwLast    bool   // the gateway (a close or a refused reopen) acted on the stream's holds after the app last did (a release or its close); the x2cli library's own close of it is quiet
	gwAt      uint64 // the act count when the gateway last acted on its holds

	reopening [2]int // the reopens of the read [0] and write [1] role out, refused or not
	dirty     bool   // listed in X2cli.dirty
	unsettled bool   // listed in X2cli.unsettled
	waiting   bool   // listed in X2cli.waiting
	ord       uint64 // the order it was first answered in, among every stream held
}

// closeOut is one close out on the connection.  A quiet close is the x2cli
// library's own close of a stream whose last hold a gateway close or a refused
// reopen removed: its answer is spent on it and the app does not hear it.
type closeOut struct {
	key   x2.StreamId
	quiet bool
}

// syncOut is one sync out on the connection.  The gateway answers syncs in the
// order it got them, with no request id, so the x2cli library spends each
// answer or refusal on the oldest one.  A stray is a sync whose write role
// ended while it was out: its answer is spent on it and dropped.
type syncOut struct {
	s     *stream
	stray bool
}

// writeModeQ says whether MODE, an x2 Openmode, opens for writing: lane, append
// or held.
func writeModeQ(mode uint8) bool {
	return mode != x2.Openmode_read
}

// wantQ says whether an open that holds S asks for the write role (WRITE) or
// the read role.
func (s *stream) wantQ(write bool) bool {
	for _, r := range s.holders {
		if writeModeQ(r.mode) == write {
			return true
		}
	}
	return false
}

// gwAct records that the gateway, by a close or a refused reopen, acted on the
// holds of stream S after any act of the app so far, or that the app's close of
// S went out, which answers those acts.
func (c *X2cli) gwAct(s *stream) {
	c.nact++
	s.gwAt = c.nact
	s.gwLast = true
}

// seenQ says whether open R ever answered stream S.
func seenQ(r *openReq, s *stream) bool {
	for _, x := range r.seen {
		if x == s {
			return true
		}
	}
	return false
}

// holdsQ says whether open R holds stream S.
func holdsQ(s *stream, r *openReq) bool {
	for _, h := range s.holders {
		if h == r {
			return true
		}
	}
	return false
}

// roleQ says whether the x2cli library holds the write role (WRITE) or the
// read role of S, live or to be reopened.
func (s *stream) roleQ(write bool) bool {
	if write {
		return s.write
	}
	return s.read
}

// liveQ says whether the write role (WRITE) or the read role of S is open on
// the current connection.
func (s *stream) liveQ(write bool) bool {
	if write {
		return s.wopen
	}
	return s.ropen
}

// needQ says whether a holder holds S through the write role (WRITE) or the
// read role: an open of that role, or the owed close, which holds the stream
// through every role the x2cli library holds until it is answered.
func (s *stream) needQ(write bool) bool {
	return s.wantQ(write) || (s.closeOwed && s.roleQ(write))
}

// syncWaitQ says whether the app's sync of S waits to go out (lib_x2cli's
// SyncWaitQ): the app owes it, it is out on no connection, and the x2cli
// library still holds the write role that it waits for.  The app made the sync
// before any close it owes on S, since Sync refuses a sync while a close is
// owed, so that close goes out behind it (resend, CloseStream).  The wait ends
// when the write role opens on the connection, and the sync goes out, or when
// the gateway refuses the write reopen and its end drops the sync (reopenEnd).
func (s *stream) syncWaitQ() bool {
	return s.syncOwed && !s.syncSent && s.write
}

// reopenReq is the x2cli library's own open of one role of a held stream after
// a lost connection.
type reopenReq struct {
	id       x2.RequestId // the x2cli library's id
	s        *stream
	write    bool // it reopens the write role; the read role otherwise
	answered bool // the gateway answered it
	heard    bool // the gateway sent an error under its id, a refusal or a timeout
	refused  bool // the gateway refused it; the role goes at the end
	reason   x2.Reason
	text     []byte // the refusal's reason and text, which the owed sync's end carries
}

// fetch is one fetch the x2cli library carries: the range [consumed, end)
// still to read on the axis its stream id names.
type fetch struct {
	id       x2.RequestId
	key      x2.StreamId // the id the app fetched: a stream, a partition or a lane
	consumed uint64      // the position consumed; the next record starts here
	end      uint64      // end of the range, exclusive
	flags    x2.FetchFlags
	out      bool   // sent on the current connection
	abort    bool   // the app's abort is out, and the end has not come
	text     []byte // the abort's text
	gone     bool   // the x2cli library aborted it and the app heard its end; its records and end are dropped
}

// credit is the pubcredit of one partition on the current connection.
type credit struct {
	limit  uint64 // the bytes the gateway takes, raised by each grant
	window uint64 // the first grant's limit
	count  uint64 // the publish bytes the x2cli library counted
	asked  bool   // the count was reported for the current limit
}

// Config is what the x2cli library is made with, and stands for lib_x2cli's
// Init and its Cmdline fields.
type Config struct {
	ProcId       ams.ProcId // proc id of the x2cli library's own request ids, and src of each Seqmsg
	Ngw          uint32     // gateways the loop dials in turn; 0 reads as 1
	Hb           bool       // ask for heartbeats
	Hbtimeout    uint32     // idle-drop deadline to ask for, in seconds; 0 keeps the gateway's
	Pubcredit    bool       // ask for pubcredit and count publishes against it
	ConnMaxRetry uint32     // passes over the rotation per outage
	ConnBackoff  uint64     // least time between two dials of one gateway, in ns
	ConnTimeout  uint64     // time a dial has to answer, in ns; 0 waits forever
	Fsid         algo.Uuid  // filesystem the cluster must name; zero takes the first one named
	Token        []byte     // bearer token; empty logs in with no credentials
	Env          string     // cluster a connect answer must name before the login goes out; empty checks none
}

// The kinds of output, in Out.Kind.
const (
	OutSend   = iota // Frame holds one or more x2 messages for the gateway, back to back
	OutEvent         // Event holds one UA message for the app, such as *x2.UAOpenedMsg
	OutDial          // the loop dials the gateway after the one it dialed last, and answers with Dialed
	OutHangup        // the loop hangs up the connection, or the dial in flight
)

// Out is one output of the x2cli library.  An event's byte slices alias the
// x2cli library's state and the gateway frame it answers, so they stay valid
// until the loop takes its next input.
type Out struct {
	Kind  int
	Frame []byte
	Event any
	beg   int // the frame's bytes in X2cli.fbuf, until Take hands it over
	end   int
}

// X2cli is the client's protocol logic.  Make one with New, call it, and take
// its outputs after each call with Take.
type X2cli struct {
	cfg   Config
	ngw   uint32    // gateways in the rotation, at least 1
	fsid  algo.Uuid // the filesystem the x2cli library is locked to; null until one is named
	phase int
	now   uint64 // the time of the last tick, ns
	clock bool   // a tick came, and the clock runs

	// The dial rotation and the retry budget.
	gwNext   uint32   // the gateway the next dial dials
	gwCur    uint32   // the gateway dialed last
	failed   []bool   // each gateway failed once before the first login
	nfailed  uint32   // gateways that failed before the first login
	everIn   bool     // a login succeeded since Start
	unreach  bool     // UAUnreachableMsg went out
	lastDial []uint64 // the time of each gateway's last dial
	dialedQ  []bool   // whether each gateway was ever dialed
	dialAt   uint64   // the time the dial out was ordered
	ntried   uint32   // gateways tried in the current pass
	nretry   uint32   // passes spent in this outage

	// The heartbeat.
	hbon      bool   // the x2cli library asked for heartbeats and the gateway granted them
	hbtimeout uint32 // the silence deadline the gateway granted at connect, in seconds; 0 until it answers
	lastin    uint64 // the start of the silence the x2cli library counts
	lastout   uint64 // the time of the last heartbeat sent
	lastTick  uint64
	paused    bool // the app holds the gateway's input (ReadPause)

	// What the connect answer said, for UAAuthOkMsg.
	connect x2.GUConnectMsg
	// The cluster a connect answer named when it was not cfg.Env, which ended
	// the x2cli library, and whether one did (Mismatch).
	announced  string
	mismatched bool

	nextId   uint64 // the value of the x2cli library's next request id
	opens    []*openReq
	openBy   map[x2.RequestId]*openReq // the opens by id; the app's ids are unique among them
	nanswer  [2]int                    // opens not ended that ask for the read [0] or write [1] role
	streams  []*stream                 // held streams, in the order they were first answered
	streamBy map[x2.StreamId]*stream   // the held streams by key
	reopens  list.List                 // the reopens out, *reopenReq, oldest first
	reopenBy map[x2.RequestId]*list.Element
	fetches  []*fetch
	fetchBy  map[x2.RequestId]*fetch // the fetches by id
	fetchAt  map[x2.StreamId]*fetch  // the fetches by stream id, one per id
	syncOut  []*syncOut              // syncs out on the connection, oldest first
	closeOut []*closeOut             // closes out on the connection, oldest first
	withheld []x2.RequestId
	credit   map[uint16]*credit
	room     []*stream // streams refused for room, in the order they were refused
	released bool      // this call released an open: tidy settles unheld streams even while no connection is logged in
	dirty    []*stream // streams whose holds changed since the last tidy (touch)
	// streams whose holds changed since the last settle (touch), which the next
	// end of an open or reopen settles (settleTouched)
	unsettled []*stream
	// streams a settle or a tidy left waiting only because an open of the app
	// that has not ended could answer them (answerOutQ): the end of the last
	// open of a role settles them again (endOpen)
	waiting  []*stream
	nstream  uint64 // streams first answered so far, which orders them (stream.ord)
	dirtyAll bool   // every stream's may have: the last open that could answer ended, or the connection changed
	check    bool   // after each tidy, check that no stream it skipped was due one (Check)
	nact     uint64 // counts the acts on holds, so a stream answered after a release knows which came last

	// The layouts the app registered (AppmsgRegister), in the order it
	// registered them, by id, by the app's number, by the cluster's number,
	// and by the request id of the ask out for each.
	appmsgs     []*appmsg
	appmsgBy    map[x2.SchemaId]*appmsg
	appmsgLocal map[uint32]*appmsg
	appmsgType  map[uint32]*appmsg
	appmsgReq   map[x2.RequestId]*appmsg

	// The app's metrics (MetricDef), in the order it defined them, by name, the
	// ones owed to the session, and whether the main connection's session holds
	// the table (metricRestate).
	metrics          []*Metric
	metricBy         map[string]*Metric
	metricSend       []*Metric
	metricTop        uint32
	metricUp         bool
	metricSettleOwed bool // the app asked to settle (MetricSettleAsk)
	metricSettleOut  bool // the settle request went out on this session
	metricSettleDone bool // the gateway answered it
	// the app asked again while the request was in flight, so another one follows its answer
	metricSettleAgain bool

	outs []Out  // the outputs since the last Take
	fbuf []byte // the bytes of the gateway frames among outs
}

// New returns an x2cli library made from CFG, which waits for Start.
func New(cfg Config) *X2cli {
	c := &X2cli{cfg: cfg, nextId: CliIdBase, credit: map[uint16]*credit{}}
	c.cfg.Token = append([]byte(nil), cfg.Token...)
	c.openBy = map[x2.RequestId]*openReq{}
	c.streamBy = map[x2.StreamId]*stream{}
	c.reopenBy = map[x2.RequestId]*list.Element{}
	c.fetchBy = map[x2.RequestId]*fetch{}
	c.fetchAt = map[x2.StreamId]*fetch{}
	c.appmsgBy = map[x2.SchemaId]*appmsg{}
	c.appmsgLocal = map[uint32]*appmsg{}
	c.appmsgType = map[uint32]*appmsg{}
	c.appmsgReq = map[x2.RequestId]*appmsg{}
	c.metricBy = map[string]*Metric{}
	c.check = Check
	c.fsid = cfg.Fsid
	c.ngw = max(cfg.Ngw, 1)
	c.lastDial = make([]uint64, c.ngw)
	c.failed = make([]bool, c.ngw)
	c.dialedQ = make([]bool, c.ngw)
	return c
}

// Take returns the outputs the x2cli library made since the last Take, in the
// order it made them, and forgets them.  They stay valid until the next call
// of the x2cli library, so the loop copies each frame out before it calls
// again.
func (c *X2cli) Take() []Out {
	c.metricFlush()
	ret := c.outs
	for i := range ret {
		if ret[i].Kind == OutSend {
			ret[i].Frame = c.fbuf[ret[i].beg:ret[i].end]
		}
	}
	c.outs = c.outs[:0]
	c.fbuf = c.fbuf[:0]
	return ret
}

// Pending returns the bytes of the frames for the gateway that the x2cli
// library made since the last Take.
func (c *X2cli) Pending() int {
	return len(c.fbuf)
}

// cliMsg is what every generated message is.
type cliMsg interface {
	Size() int
	Encode(buf []byte) int
}

// cliType returns the message type of FRAME, or 0 when it holds no header.
func cliType(frame []byte) uint32 {
	if len(frame) < 8 {
		return 0
	}
	return binary.LittleEndian.Uint32(frame)
}

// send puts the frame of the gateway message MSG out, after the outputs so far.
func (c *X2cli) send(msg cliMsg) {
	n := msg.Size()
	at := len(c.fbuf)
	c.fbuf = append(c.fbuf, make([]byte, n)...)
	msg.Encode(c.fbuf[at:])
	c.sent(at)
}

// sendRaw puts FRAME, one whole x2 message, out as it is.
func (c *X2cli) sendRaw(frame []byte) {
	at := len(c.fbuf)
	c.fbuf = append(c.fbuf, frame...)
	c.sent(at)
}

// sent puts the frame at AT of the frame buffer out: it joins the output
// before it when that holds the frames just before it, so a run of frames is
// one output.
func (c *X2cli) sent(at int) {
	if k := len(c.outs) - 1; k >= 0 && c.outs[k].Kind == OutSend && c.outs[k].end == at {
		c.outs[k].end = len(c.fbuf)
		return
	}
	c.outs = append(c.outs, Out{Kind: OutSend, beg: at, end: len(c.fbuf)})
}

// tell puts the event EV, a pointer to a UA message, out for the app.
func (c *X2cli) tell(ev any) {
	c.outs = append(c.outs, Out{Kind: OutEvent, Event: ev})
}

// order puts the order KIND, OutDial or OutHangup, out for the loop.
func (c *X2cli) order(kind int) {
	c.outs = append(c.outs, Out{Kind: kind})
}

// cliId returns the x2cli library's next request id: the config's proc id and
// a count from 2^40.
func (c *X2cli) cliId() x2.RequestId {
	id := x2.RequestId{ProcId: c.cfg.ProcId, Value: c.nextId}
	c.nextId++
	return id
}

// cliIdQ says whether ID is one of the x2cli library's own request ids.
func (c *X2cli) cliIdQ(id x2.RequestId) bool {
	return id.ProcId == c.cfg.ProcId && id.Value >= CliIdBase
}

// appIdOkQ says whether ID may be an app's request id: its proc is not 0, and
// its value is below 2^40.
func appIdOkQ(id x2.RequestId) bool {
	return id.ProcId.Value != 0 && id.Value < CliIdBase
}

// defaultId returns the default request id, proc 0 and value 1, under which the
// gateway answers a refused Seqmsg and a refused sync.
func defaultId() x2.RequestId {
	var id x2.RequestId
	id.Init()
	return id
}

// nullStream returns the null stream id, every axis absent, which a
// UAGwErrorMsg carries when it names no stream.  Zero is a real id.
func nullStream() x2.StreamId {
	var id x2.StreamId
	id.Init()
	return id
}

// handleStream returns the stream ID names, with the lane taken off a write
// handle.  An id with no stream axis names a partition or a lane, and stays as
// it is.
func handleStream(id x2.StreamId) x2.StreamId {
	if id.Stream() != streamNone {
		id.SetLane(laneNone)
	}
	return id
}

// loggedInQ says whether a connection is logged in.
func (c *X2cli) loggedInQ() bool {
	return c.phase == phUp
}

// connectedQ says whether a connection is up, logged in or not.
func (c *X2cli) connectedQ() bool {
	return c.phase == phConnect || c.phase == phAuth || c.phase == phUp
}

// refuse returns the refusal of a request for WHY, naming SEQ, the first record
// of a publish that did not go out.
func refuse(why uint8, seq uint64) *Refusal {
	return &Refusal{Why: why, Seq: seq}
}

// runningQ says whether the x2cli library takes app requests: it started and
// has not ended.
func (c *X2cli) runningQ() bool {
	return c.phase != phIdle && c.phase != phEnded
}

// end ends the x2cli library for REASON, an x2.Reason value.  A connection
// that is up is hung up and the app hears UADisconnectedMsg; a dial out is hung
// up.  Each owed sync ends, UASyncEndMsg why 3.  Then the app hears UAEndedMsg
// with REASON.
func (c *X2cli) end(reason uint16) {
	if c.connectedQ() || c.phase == phDialing {
		c.order(OutHangup)
	}
	if c.connectedQ() {
		c.tell(&x2.UADisconnectedMsg{})
	}
	c.phase = phEnded
	for _, s := range c.streams {
		c.endSync(s, x2.UASyncEndMsg_why_x2cli_ended, x2.Reason{}, nil)
	}
	c.tell(&x2.UAEndedMsg{Reason: x2.Reason{Value: reason}})
}

// -----------------------------------------------------------------------------
// The loop's reports

// Start starts the x2cli library (lib_x2cli's BeginConnect): it orders the
// first dial, of gateway 0 of the rotation.  A Start on a running x2cli
// library is ignored, and one after UAEndedMsg is refused why 1.
func (c *X2cli) Start() *Refusal {
	defer c.tidy()
	switch c.phase {
	case phIdle:
		c.dial()
	case phEnded:
		return refuse(x2.Refusal_why_not_running, 0)
	}
	return nil
}

// Dialed takes the loop's answer to the dial it was ordered, OK when the
// connection came up (lib_x2cli's Connect).  An answer when no dial is out is
// dropped.
func (c *X2cli) Dialed(ok bool) {
	defer c.tidy()
	if c.phase == phDialing {
		c.dialed(ok)
	}
}

// Lost takes the loop's word that the connection ended under it: the socket's
// end of file, or a read or a write that failed.  The loop has let go of the
// connection already, so the x2cli library orders no hangup.
func (c *X2cli) Lost() {
	defer c.tidy()
	if c.connectedQ() {
		c.lose()
	}
}

// BadFrame takes the loop's word that it could not frame the connection's
// bytes, as lib_x2cli takes a length its framing refuses: the x2cli library
// hangs the connection up and takes it as lost.
func (c *X2cli) BadFrame() {
	defer c.tidy()
	if c.connectedQ() {
		c.order(OutHangup)
		c.lose()
	}
}

// Tick takes the time NOW, in ns, from the loop's clock.  It may come at any
// cadence; the heartbeat, the silence count, a dial's deadline and the backoff
// between dials all run on it.
func (c *X2cli) Tick(now uint64) {
	defer c.tidy()
	if c.phase != phEnded {
		c.tick(now)
	}
}

// Frame takes FRAME, one whole x2 message the loop read from the connection
// (lib_x2cli's cd_conn_read_Step).  Every frame counts as input for the
// silence count.  A frame that comes while no connection is up is dropped.
func (c *X2cli) Frame(frame []byte) {
	defer c.tidy()
	if len(frame) >= 8 && int(binary.LittleEndian.Uint32(frame[4:])) == len(frame) && c.connectedQ() {
		c.lastin = c.now
		c.gwFrame(frame)
	}
}

// -----------------------------------------------------------------------------
// The connection: the model's Dial and Lose

// dial dials the next gateway of the rotation (Dial) as soon as its backoff
// allows: at once with the order OutDial, or at a later tick (phWait).  The
// loop keeps the same rotation, so the order names no gateway.
func (c *X2cli) dial() {
	g := c.gwNext
	if c.dialedQ[g] && c.now < c.lastDial[g]+c.cfg.ConnBackoff {
		c.phase = phWait
		return
	}
	c.dialedQ[g] = true
	c.lastDial[g] = c.now
	c.dialAt = c.now
	c.gwCur = g
	c.gwNext = (g + 1) % c.ngw
	c.phase = phDialing
	c.order(OutDial)
}

// gwFailed counts a failure of kind WHY of the gateway dialed last, before the
// first login of the x2cli library.  Once every gateway of the rotation failed
// once, the app hears UAUnreachableMsg naming the last failure, at most once,
// and the x2cli library goes on dialing.  After the first login nothing is
// counted.
func (c *X2cli) gwFailed(why uint8) {
	if c.everIn || c.unreach {
		return
	}
	if !c.failed[c.gwCur] {
		c.failed[c.gwCur] = true
		c.nfailed++
	}
	if c.nfailed >= c.ngw {
		c.unreach = true
		c.tell(&x2.UAUnreachableMsg{Why: why})
	}
}

// redial spends one try from the retry budget, after a failed dial or an ended
// connection, and dials the next gateway.  A pass over the rotation that ends
// spends one of conn_max_retry, and with none left the x2cli library ends
// (UAEndedMsg, reason Gateway_unreachable).
func (c *X2cli) redial() {
	c.ntried++
	if c.ntried >= c.ngw {
		if c.nretry >= c.cfg.ConnMaxRetry {
			c.end(x2.Reason_Gateway_unreachable)
			return
		}
		c.nretry++
		c.ntried = 0
	}
	c.dial()
}

// dialed takes the loop's answer to a dial.  A failed dial spends a try.  A
// connection that is up is sent the connect: the heartbeat ask, the idle
// deadline, the signature of this build's codec, the filesystem the x2cli
// library is locked to, and the pubcredit ask.
func (c *X2cli) dialed(ok bool) {
	if !ok {
		c.phase = phWait
		c.gwFailed(x2.UAUnreachableMsg_why_dial)
		c.redial()
		return
	}
	c.phase = phConnect
	c.lastin = c.now
	c.lastout = c.now
	c.hbon = false
	c.hbtimeout = 0
	var msg x2.UGConnectMsg
	msg.Init()
	if c.cfg.Hb {
		msg.Heartbeat = 1
	}
	msg.Hbtimeout = c.cfg.Hbtimeout
	msg.Signature.Signature = lib_x2prot.Client_Signature
	msg.Protover = x2.Protover{Major: x2.Nsversion_major, Minor: x2.Nsversion_minor}
	msg.Fsid = c.fsid
	if c.cfg.Pubcredit {
		msg.Pubcredit = 1
	}
	c.send(&msg)
}

// lose implements the model's Lose: the connection is gone, and with it every
// answer the gateway owed on it.  The app hears UADisconnectedMsg.  No stream
// is open on the connection any more, the gateway holds none open, and roles
// stay as they are until the login settles them.  Syncs and closes out are
// lost, so an owed sync or close is owed again, and strays are gone with their
// answers. Released opens are gone, and a refusal whose end never came is
// settled.  A fetch goes back to waiting for its stream, except one that cannot
// go on: one the x2cli library aborted is dropped, one whose app abort was out
// ends with retcode 1, one out on a forgotten stream ends with retcode 1, and
// one whose range is delivered ends with retcode 0.  Pubcredit grants and room
// marks die with the connection.  Then the loss spends a try, and the x2cli
// library dials again.
func (c *X2cli) lose() {
	c.tell(&x2.UADisconnectedMsg{})
	c.metricLost()
	if c.phase != phUp {
		c.gwFailed(x2.UAUnreachableMsg_why_lost)
	}
	for _, s := range c.streams {
		s.wopen = false
		s.ropen = false
		s.gwOpen = false
		s.nreopen = 0
		s.reopening = [2]int{}
		s.syncSent = false
		s.closeSent = false
	}
	c.dirtyAll = true
	c.syncOut = nil
	c.closeOut = nil
	c.withheld = nil
	c.credit = map[uint16]*credit{}
	c.room = nil
	for _, r := range append([]*openReq(nil), c.opens...) {
		r.out = false
		if r.closing {
			c.forgetOpen(r)
		}
	}
	// a refusal whose end never came is settled here, the write role first
	for _, write := range []bool{true, false} {
		for e := c.reopens.Front(); e != nil; e = e.Next() {
			o := e.Value.(*reopenReq)
			if o.refused && o.write == write && o.s.held {
				c.refusal(o.s, write, false, o.reason, o.text)
			}
		}
	}
	c.reopens.Init()
	clear(c.reopenBy)
	for _, f := range append([]*fetch(nil), c.fetches...) {
		s := c.heldStream(f.key)
		switch {
		case f.gone:
			c.dropFetch(f)
		case f.abort:
			c.dropFetch(f)
			c.tell(&x2.UAFetchEndMsg{RequestId: f.id, Retcode: 1, Text: f.text})
		case f.out && (s == nil || c.forgottenQ(s)):
			c.dropFetch(f)
			c.tell(&x2.UAFetchEndMsg{RequestId: f.id, Retcode: 1})
		case f.end != liveTail && f.consumed >= f.end:
			c.dropFetch(f)
			c.tell(&x2.UAFetchEndMsg{RequestId: f.id, Retcode: 0})
		default:
			f.out = false
		}
	}
	c.phase = phWait
	c.redial()
}

// forgottenQ says whether stream S is forgotten in all but its row: the x2cli
// library holds no role on it, no holder needs one, and every open or reopen
// that could answer it has ended.
func (c *X2cli) forgottenQ(s *stream) bool {
	return !s.write && !s.read && !s.needQ(true) && !s.needQ(false) && !c.couldAnswerAnyQ(s)
}

// tick takes the time NOW.  A dial that has not answered within conn_timeout is
// hung up and counts as failed.  A dial that waits for its backoff goes out
// once the backoff passes.  On a connection that heartbeats, a heartbeat goes
// out once a second, and a connection silent longer than its deadline
// (silenceNs) is hung up.  The
// silence counts only time the x2cli library watched: a tick long after the one
// before restarts the count, and so does every tick while the app holds the
// input.
func (c *X2cli) tick(now uint64) {
	if !c.clock {
		c.startClock(now)
	}
	if now-c.lastTick > tickGapNs || c.paused {
		c.lastin = now
	}
	c.lastTick = now
	c.now = now
	switch {
	case c.phase == phDialing:
		if c.cfg.ConnTimeout > 0 && now-c.dialAt >= c.cfg.ConnTimeout {
			c.order(OutHangup)
			c.phase = phWait
			c.gwFailed(x2.UAUnreachableMsg_why_timeout)
			c.redial()
		}
	case c.phase == phWait:
		c.dial()
	case c.connectedQ() && c.hbon:
		if now-c.lastin > c.silenceNs() {
			c.order(OutHangup)
			c.lose()
			return
		}
		if now-c.lastout >= hbBeatNs {
			c.lastout = now
			c.send(&x2.HbMsg{})
		}
	}
}

// silenceNs returns the gateway silence, in ns, after which the x2cli library
// hangs the connection up: the deadline the gateway granted at connect
// (GUConnectMsg.hbtimeout), and before the connect answer, or when it grants 0,
// the native framing's 10 seconds.
func (c *X2cli) silenceNs() uint64 {
	if c.hbtimeout != 0 {
		return uint64(c.hbtimeout) * 1e9
	}
	return hbSilenceNs
}

// startClock takes NOW, the first tick the x2cli library sees, as the start of
// its clock.  Every time the x2cli library noted before it, the dial out, each
// gateway's last dial and the silence count, moves to NOW, so a deadline runs
// from the first tick whatever the order of Start and that tick.
func (c *X2cli) startClock(now uint64) {
	c.clock = true
	c.lastTick = now
	c.dialAt = now
	c.lastin = now
	c.lastout = now
	for g := range c.lastDial {
		if c.dialedQ[g] {
			c.lastDial[g] = now
		}
	}
}

// -----------------------------------------------------------------------------
// The gateway's frames

// gwFrame acts on one frame from the gateway.  A message the x2cli library
// consumes and cannot decode breaks the protocol.  Any other message reaches
// the app as it came (UAGwMsg).
func (c *X2cli) gwFrame(frame []byte) {
	var err error
	switch cliType(frame) {
	case x2.GUConnectMsg_Type:
		var msg x2.GUConnectMsg
		if err = msg.Decode(frame); err == nil {
			c.cConnect(&msg)
		}
	case x2.GUAuthMsg_Type:
		var msg x2.GUAuthMsg
		if err = msg.Decode(frame); err == nil {
			c.cAuth(&msg)
		}
	case x2.HbMsg_Type:
		// input like any other; the silence count restarted above
	case x2.GUOpenStreamResponseMsg_Type:
		var msg x2.GUOpenStreamResponseMsg
		if err = msg.Decode(frame); err == nil {
			c.cOpenResp(&msg)
		}
	case x2.GUEndRequestMsg_Type:
		var msg x2.GUEndRequestMsg
		if err = msg.Decode(frame); err == nil {
			c.cEnd(&msg, frame)
		}
	case x2.GUErrorMsg_Type:
		var msg x2.GUErrorMsg
		if err = msg.Decode(frame); err == nil {
			c.cError(&msg)
		}
	case x2.GUPubcreditMsg_Type:
		var msg x2.GUPubcreditMsg
		if err = msg.Decode(frame); err == nil {
			c.cPubcredit(&msg)
		}
	case x2.GUSyncMsg_Type:
		var msg x2.GUSyncMsg
		if err = msg.Decode(frame); err == nil {
			c.cSync(&msg)
		}
	case x2.GUCloseStreamMsg_Type:
		var msg x2.GUCloseStreamMsg
		if err = msg.Decode(frame); err == nil {
			c.cClose(&msg)
		}
	case x2.GUAckMsg_Type:
		var msg x2.GUAckMsg
		if err = msg.Decode(frame); err == nil {
			c.cAck(&msg)
		}
	case x2.Txnmsg_Type:
		var msg x2.Txnmsg
		if err = msg.Decode(frame); err == nil {
			c.cTxn(&msg, frame)
		}
	case x2.GapMsg_Type:
		var msg x2.GapMsg
		if err = msg.Decode(frame); err == nil {
			c.cGap(&msg)
		}
	case x2.GUCmdOutputMsg_Type:
		// the output of an appmsg ask is the x2cli library's, and any other
		// command's is the app's, so one that does not decode is the app's too
		var msg x2.GUCmdOutputMsg
		if msg.Decode(frame) != nil || !c.cCmdOutput(&msg) {
			c.tell(&x2.UAGwMsg{Msg: frame})
		}
	case x2.GUQueryRecMsg_Type:
		// an answer to a query reaches the app with the app's numbers
		var msg x2.GUQueryRecMsg
		if msg.Decode(frame) == nil {
			c.appmsgInQueryRec(&msg)
		}
		c.tell(&x2.UAGwMsg{Msg: frame})
	default:
		c.tell(&x2.UAGwMsg{Msg: frame})
	}
	if err != nil {
		c.end(x2.Reason_Protocol_error)
	}
}

// cConnect implements CConnect: the connect answer.  A connect answer when none
// is out breaks the protocol.  A filesystem other than the one the x2cli
// library is locked to ends the x2cli library (reason Bad_filesystem).  The
// gateway judged this client's protocol version before it answered, so the
// answer is the acceptance.  An answer that names a cluster other than
// cfg.Env, the cluster the operator meant, ends the x2cli library (reason
// Unauthorized) before any login goes out, so the token stays here
// (cluster_mismatch in lib_x2cli's In_GUConnectMsg), and Mismatch returns the
// name it gave.  Otherwise the first answer locks the x2cli library to its
// filesystem, and the x2cli library logs in: with the token as an OAUTHBEARER
// bearer, or with empty credentials, which keep the connection's own identity.
func (c *X2cli) cConnect(msg *x2.GUConnectMsg) {
	var null algo.Uuid
	switch {
	case c.phase != phConnect:
		c.end(x2.Reason_Protocol_error)
	case c.fsid != null && msg.Fsid != c.fsid:
		c.end(x2.Reason_Bad_filesystem)
	case c.cfg.Env != "" && string(msg.Clustername) != c.cfg.Env:
		c.announced, c.mismatched = string(msg.Clustername), true
		c.end(x2.Reason_Unauthorized)
	default:
		if c.fsid == null {
			c.fsid = msg.Fsid
		}
		c.connect = *msg
		c.hbtimeout = msg.Hbtimeout
		c.connect.Clustername = append([]byte(nil), msg.Clustername...)
		c.hbon = c.cfg.Hb && msg.Heartbeat != 0
		var auth x2.UGAuthMsg
		auth.Init()
		auth.Status.Value = x2.AuthStatus_success
		if len(c.cfg.Token) != 0 {
			auth.Mechanism = []byte("OAUTHBEARER")
			auth.Data = []byte("n,,\x01auth=Bearer " + string(c.cfg.Token) + "\x01\x01")
		}
		c.phase = phAuth
		c.send(&auth)
	}
}

// Mismatch returns the config's Env and the cluster a connect answer named
// when it was not that Env, which ended the x2cli library, or two empty
// strings when no answer did.  INTENDED is never empty after a mismatch.
func (c *X2cli) Mismatch() (intended, announced string) {
	if c.mismatched {
		intended, announced = c.cfg.Env, c.announced
	}
	return
}

// cAuth implements CAuth: the login answer.  A login answered unavailable, a
// valid credential the cluster admits no login for now, is a lost connection:
// the x2cli library hangs up and dials again within its retry budget.  Any other
// refused login ends the x2cli library (reason Unauthorized).  An accepted one clears the retry budget and
// tells the app (UAAuthOkMsg), with what the connect answer said.  Then the
// x2cli library restates what the last connection took with it, in order: every
// open the gateway has not ended goes out under the app's id, in the order the
// app made them; then, for each held stream and each role, a role no holder
// holds lapses, a role that a resent open could answer waits for it, and any
// other role a holder holds is opened again under an id of the x2cli library's,
// the write role ahead of the read role, in the order the streams were first
// answered.
func (c *X2cli) cAuth(msg *x2.GUAuthMsg) {
	if c.phase != phAuth {
		c.end(x2.Reason_Protocol_error)
		return
	}
	if msg.Status.Value == x2.AuthStatus_unavailable {
		c.order(OutHangup)
		c.lose()
		return
	}
	if msg.Status.Value != x2.AuthStatus_success {
		c.end(x2.Reason_Unauthorized)
		return
	}
	c.phase = phUp
	c.dirtyAll = true
	c.everIn = true
	c.ntried = 0
	c.nretry = 0
	c.tell(&x2.UAAuthOkMsg{
		Acklevel:    c.connect.Acklevel,
		Hbtimeout:   c.connect.Hbtimeout,
		User:        msg.Username,
		Clustername: c.connect.Clustername,
	})
	for _, r := range c.opens {
		if !r.ended {
			c.sendOpen(r)
		}
	}
	for _, s := range c.streams {
		for _, write := range []bool{true, false} {
			switch {
			case !s.needQ(write):
				// no holder holds the role: it lapses here
				if s.roleQ(write) {
					c.dropRole(s, write)
				}
			case c.answerOutQ(write):
				// a resent open of the role will answer it, or its end
				// settles the role
				c.wait(s)
			default:
				c.sendReopen(s, write)
			}
		}
	}
	// the layouts the app registered are asked for now, again when an ask
	// went with a lost connection
	c.appmsgLogin()
	c.metricRestate()
}

// sendOpen sends the app's open R under its own id.  A replica tag of zero goes
// out as A, the tag x2write and x2read open under.
func (c *X2cli) sendOpen(r *openReq) {
	r.out = true
	c.emitOpen(r.id, r.mode, r.replica, r.name)
}

// sendReopen opens one role of held stream S again under an id of the x2cli
// library's, by the name the gateway resolved: the write role (WRITE) in the
// mode and replica of the first answer that granted it, or the read role.
func (c *X2cli) sendReopen(s *stream, write bool) {
	id := c.cliId()
	s.nreopen++
	s.reopening[roleIdx(write)]++
	c.reopenBy[id] = c.reopens.PushBack(&reopenReq{id: id, s: s, write: write})
	if write {
		c.emitOpen(id, s.wmode, s.wreplica, s.name)
	} else {
		c.emitOpen(id, x2.Openmode_read, 0, s.name)
	}
}

// emitOpen sends an open of NAME in MODE and REPLICA under request id ID.
func (c *X2cli) emitOpen(id x2.RequestId, mode, replica uint8, name []byte) {
	var msg x2.UGOpenStreamMsg
	msg.Init()
	msg.RequestId = id
	msg.Mode.Value = mode
	msg.Replica = replica
	if msg.Replica == 0 {
		msg.Replica = 'A'
	}
	msg.Name = name
	c.send(&msg)
}

// openFind returns the app's open that is out under ID, or nil.
func (c *X2cli) openFind(id x2.RequestId) *openReq {
	if r := c.openBy[id]; r != nil && r.out {
		return r
	}
	return nil
}

// reopenFind returns the x2cli library's reopen out under ID, or nil.
func (c *X2cli) reopenFind(id x2.RequestId) *reopenReq {
	if e := c.reopenBy[id]; e != nil {
		return e.Value.(*reopenReq)
	}
	return nil
}

// fetchFind returns the fetch the x2cli library carries under ID, or nil.
func (c *X2cli) fetchFind(id x2.RequestId) *fetch {
	return c.fetchBy[id]
}

// heldStream returns the held stream whose UAOpenedMsg id is KEY, or nil.
func (c *X2cli) heldStream(key x2.StreamId) *stream {
	return c.streamBy[key]
}

// cOpenResp implements COpenResp: an open answer, under the id of the app's
// open or of a reopen.  An answer under any other id breaks the protocol.
func (c *X2cli) cOpenResp(msg *x2.GUOpenStreamResponseMsg) {
	if r := c.openFind(msg.RequestId); r != nil {
		c.openAnswer(r, msg)
	} else if o := c.reopenFind(msg.RequestId); o != nil {
		c.reopenAnswer(o, msg)
	} else {
		c.end(x2.Reason_Protocol_error)
	}
}

// openAnswer takes the answer MSG to the app's open R.  A stream no open
// answered before becomes a held stream.  The answer grants the stream the role
// of R's mode (grant), and R holds the stream from here on.  The app hears
// UAOpenedMsg under R's id.  An open the app ended meanwhile holds nothing: a
// stream it answers that nothing holds is closed once nothing out could answer
// it (tidy).  The app hears that close when it held the stream before, and the
// close of a stream that only this answer opened is quiet.
func (c *X2cli) openAnswer(r *openReq, msg *x2.GUOpenStreamResponseMsg) {
	key := handleStream(msg.StreamId)
	s := c.heldStream(key)
	fresh := s == nil
	if fresh {
		s = &stream{key: key, handle: msg.StreamId, name: append([]byte(nil), msg.Name...), held: true, ord: c.nstream}
		c.nstream++
		c.streams = append(c.streams, s)
		c.streamBy[key] = s
		c.touch(s)
	}
	if r.closing {
		// a released open sends no UAOpenedMsg.  Its answer opens its role on
		// the connection when the role has not lapsed, so an owed sync and
		// publishes go out; the role is settled at the open's end.  Either
		// way the gateway now holds the stream open, so a stream left unheld
		// is closed (tidy).
		// the release is the app's act on a stream it held, unless the
		// gateway acted on it since.  The app never heard of a fresh stream,
		// so the gateway's answer is the last act on it.
		if fresh {
			c.gwAct(s)
		} else if r.relAt > s.gwAt {
			s.gwLast = false
		}
		if s.roleQ(writeModeQ(r.mode)) {
			c.grant(s, writeModeQ(r.mode), r.mode, r.replica, msg.StreamId, msg.EndSeq)
		} else {
			c.gwHolds(s, msg.StreamId)
		}
		return
	}
	c.grant(s, writeModeQ(r.mode), r.mode, r.replica, msg.StreamId, msg.EndSeq)
	// an open that held the stream before is answered again after a lost
	// connection: the app hears a reopen
	reopen := holdsQ(s, r)
	if !reopen {
		s.holders = append(s.holders, r)
		r.streams = append(r.streams, s)
		if !seenQ(r, s) {
			r.seen = append(r.seen, s)
		}
	}
	c.emitOpened(r.id, s, msg, writeModeQ(r.mode), reopen)
}

// reopenAnswer takes the answer MSG to the x2cli library's reopen O of one
// role.  The stream takes the role back (grant), and the app hears UAOpenedMsg
// under the id of the first open that holds it in that role.  When only the
// owed close holds the role, the role opens silently; when nothing holds it, it
// grants nothing.  A stream the x2cli library forgot while the reopen was out
// is closed instead, and its UAClosedMsg reaches the app.
func (c *X2cli) reopenAnswer(o *reopenReq, msg *x2.GUOpenStreamResponseMsg) {
	s := o.s
	if !o.answered {
		o.answered = true
		s.nreopen--
	}
	if !s.held {
		c.sendClose(s.key, msg.StreamId, s.gwLast)
		return
	}
	switch {
	case s.wantQ(o.write):
		c.grant(s, o.write, s.wmode, s.wreplica, msg.StreamId, msg.EndSeq)
		for _, r := range s.holders {
			if writeModeQ(r.mode) == o.write {
				c.emitOpened(r.id, s, msg, o.write, true)
				break
			}
		}
	case s.needQ(o.write):
		// only the owed close holds the role: it opens, and the app hears
		// nothing
		c.grant(s, o.write, s.wmode, s.wreplica, msg.StreamId, msg.EndSeq)
	default:
		// no holder holds the role any more: the answer grants nothing, and
		// the role lapses at the reopen's end
		c.gwHolds(s, msg.StreamId)
	}
}

// grant takes an answer that opened stream S on the connection under ID at EOF,
// in the write role (WRITE, from an open in MODE and REPLICA) or the read role.
// The gateway grants the read role with every open, so a write answer opens
// both roles and sets the write handle, and the write role's next position, its
// eof, when it grants the role: an answer for a write role already open on the
// connection may come from an eof query that misses records sent since, so it
// leaves the next position alone.  A read answer leaves both alone.  The first
// write answer fixes the mode and replica a reopen of the write role
// uses.  Then S sends what waited for it (resend).
func (c *X2cli) grant(s *stream, write bool, mode, replica uint8, id x2.StreamId, eof uint64) {
	if write {
		if !s.wset {
			s.wset = true
			s.wmode = mode
			s.wreplica = replica
		}
		if !s.wopen {
			s.next = eof
		}
		s.write = true
		s.wopen = true
		s.handle = id
		// the gateway grants the read role with every open, so a read holder
		// is served by this answer and needs no read reopen
		s.read = true
		s.ropen = true
	} else {
		s.read = true
		s.ropen = true
		if !s.wopen {
			s.handle = id
		}
	}
	s.gwOpen = true
	c.resend(s)
}

// gwHolds takes an answer for S under ID that opens no role: the gateway holds
// S open on the connection all the same, and what waits for that goes out.
func (c *X2cli) gwHolds(s *stream, id x2.StreamId) {
	if !s.wopen {
		s.handle = id
	}
	s.gwOpen = true
	c.resend(s)
}

// resend sends, ahead of the UAOpenedMsg of an answer, what waited for the
// gateway to hold stream S open on the connection: its fetch from the position
// consumed, once no reopen of the read role is out (the reopen's end sends it, or
// ends it with retcode 1 when refused, as lib_x2cli's StreamReread does); its owed
// sync, once the write role is open; and its owed close.
// The sync goes ahead of the close, which takes the write role the sync needs.
// Each goes out once per connection, so every answer and every end of a reopen
// may call this.
//
// Take an app that syncs a stream it appends to, closes it, and loses the
// connection before either is answered.  The login reopens the stream's read
// role and its write role under two ids, and the gateway may answer either one
// first.  When the read answer comes first, the write role is not open yet, so
// the sync waits for the write answer.  A close sent at the read answer would
// reach the gateway ahead of the sync.  The gateway would then refuse the sync
// or answer it after the close, and the close's answer ends the sync, so the
// app hears neither.  So the close waits behind a sync that waits (syncWaitQ),
// and the gateway reads the two in the order the app made them, whichever
// answer comes first.  The close goes out with the write answer, right behind
// the sync, or at the end of a refused write reopen, which drops the sync
// (reopenEnd).
func (c *X2cli) resend(s *stream) {
	if !s.gwOpen {
		return
	}
	if f := c.fetchAt[s.key]; f != nil && !f.out && !c.reopenOutQ(s, false) {
		c.sendFetch(f)
	}
	if s.syncOwed && !s.syncSent && s.wopen {
		c.wSync(s)
	}
	if s.closeOwed && !s.closeSent && !s.syncWaitQ() {
		c.wClose(s)
	}
}

// emitOpened tells the app, under ID, that stream S opened as MSG says, in the
// write role (WRITE) or the read role, a REOPEN when the open held S before.
func (c *X2cli) emitOpened(id x2.RequestId, s *stream, msg *x2.GUOpenStreamResponseMsg, write, reopen bool) {
	c.tell(&x2.UAOpenedMsg{
		RequestId:  id,
		StreamId:   s.key,
		Eof:        msg.EndSeq,
		BegSeq:     msg.BegSeq,
		PartBegSeq: msg.PartBegSeq,
		Single:     msg.Single,
		Reopen:     reopen,
		Write:      write,
		Name:       s.name,
	})
}

// cEnd implements CEnd: the end of a request.  The second end of a fetch whose
// abort crossed its own end is withheld.  The end of the app's open completes
// it (openEnd), the end of a reopen is withheld (reopenEnd), and the end of a
// fetch ends it (fetchEnd).  An end under any other id is the end of something
// the app sent itself, a query, a command or a watch, and reaches the app as it
// came (UAGwMsg).
func (c *X2cli) cEnd(msg *x2.GUEndRequestMsg, frame []byte) {
	for i, id := range c.withheld {
		if id == msg.RequestId {
			c.withheld = append(c.withheld[:i], c.withheld[i+1:]...)
			return
		}
	}
	if c.appmsgEnd(msg) {
		// the end of an appmsg ask is the x2cli library's
	} else if c.metricEnd(msg) {
		// the answer to the metric settle request reaches the app as every end does
		c.tell(&x2.UAGwMsg{Msg: frame})
	} else if r := c.openFind(msg.RequestId); r != nil {
		c.openEnd(r, msg)
	} else if o := c.reopenFind(msg.RequestId); o != nil {
		c.reopenEnd(o, msg)
	} else if f := c.fetchFind(msg.RequestId); f != nil && f.out {
		c.fetchEnd(f, msg)
	} else {
		c.tell(&x2.UAGwMsg{Msg: frame})
	}
}

// openEnd takes the end MSG of the app's open R.  The app hears UAOpenEndMsg,
// unless it ended the open itself, and then the x2cli library forgets it.  Then
// the roles are settled (settleTouched): a role of a held stream that this send
// of R did not open again is reopened, or lapses when no holder holds it.  The
// app owns R's id until its CloseOpen, even when R holds no stream.  With R no
// longer out, a stream nothing holds may now be closed (tidy).
func (c *X2cli) openEnd(r *openReq, msg *x2.GUEndRequestMsg) {
	r.out = false
	c.endOpen(r)
	if r.closing {
		c.forgetOpen(r)
	} else {
		c.tell(&x2.UAOpenEndMsg{RequestId: r.id, Retcode: msg.Retcode, Text: msg.Text})
	}
	for _, s := range r.seen {
		c.touch(s)
	}
	c.settleTouched()
}

// answerOutQ says whether an open of the app in the write role (WRITE) or the
// read role has not ended, so its answer could open that role: one out on the
// connection, released or not, or one that waits to be sent again at login.
func (c *X2cli) answerOutQ(write bool) bool {
	return c.nanswer[roleIdx(write)] > 0
}

// endOpen marks the app's open R ended: its answer can open no role any more.
// The end of the last open of R's role leaves every stream that waited for
// the opens to be settled and tidied again (waiting, touch).
func (c *X2cli) endOpen(r *openReq) {
	r.ended = true
	role := roleIdx(writeModeQ(r.mode))
	c.nanswer[role]--
	if c.nanswer[role] == 0 {
		todo := c.waiting
		c.waiting = nil
		for _, s := range todo {
			s.waiting = false
			c.touch(s)
		}
	}
}

// couldAnswerQ says whether an open or a reopen that could answer stream S in
// the write role (WRITE) or the read role has not ended.
func (c *X2cli) couldAnswerQ(s *stream, write bool) bool {
	return c.answerOutQ(write) || c.reopenOutQ(s, write)
}

// dropRole ends the x2cli library's write role (WRITE) or read role on stream
// S.
func (c *X2cli) dropRole(s *stream, write bool) {
	if write {
		c.endWrite(s, x2.Reason{}, nil)
	} else {
		s.read = false
		s.ropen = false
		c.touch(s)
	}
}

// endSync ends the owed sync of stream S, when it has one: the app hears
// UASyncEndMsg for WHY, with the gateway's REASON and TEXT.
func (c *X2cli) endSync(s *stream, why uint8, reason x2.Reason, text []byte) {
	if s.syncOwed {
		s.syncOwed = false
		s.syncSent = false
		c.tell(&x2.UASyncEndMsg{StreamId: s.key, Why: why, Reason: reason, Text: text})
	}
}

// endWrite ends the x2cli library's write role on stream S, and the owed sync
// and the room mark go with it: the sync ends, UASyncEndMsg why 2, with the
// REASON and TEXT of a refused reopen.  A sync that is out becomes a stray, so
// its answer is spent on it.
func (c *X2cli) endWrite(s *stream, reason x2.Reason, text []byte) {
	if s.syncOwed && s.syncSent {
		for _, o := range c.syncOut {
			if o.s == s {
				o.stray = true
			}
		}
	}
	s.write = false
	s.wopen = false
	c.touch(s)
	c.endSync(s, x2.UASyncEndMsg_why_role_ended, reason, text)
	for i, x := range c.room {
		if x == s {
			c.room = append(c.room[:i], c.room[i+1:]...)
			break
		}
	}
}

// closeDone completes the owed close of stream S when nothing holds S any more:
// no open holds it and the x2cli library holds no role the close could hold.
func (c *X2cli) closeDone(s *stream) {
	if len(s.holders) == 0 && s.closeOwed && !s.write && !s.read {
		s.closeOwed = false
		s.closeSent = false
		c.touch(s)
	}
}

// settleRole settles the write role (WRITE) or the read role of stream S, given
// whether an open or a reopen that could answer it is out (ANSWERABLE): a role
// open on the connection or one something could answer waits; a role nothing
// holds lapses; a role something holds is opened again.
func (c *X2cli) settleRole(s *stream, write bool, answerable bool) {
	if !s.liveQ(write) && answerable && !c.reopenOutQ(s, write) && (s.needQ(write) || s.roleQ(write)) {
		// only an open of the app could answer the role: the end of the last
		// such open settles it
		c.wait(s)
	}
	if s.liveQ(write) || answerable {
	} else if !s.needQ(write) {
		if s.roleQ(write) {
			c.dropRole(s, write)
		}
	} else if c.phase == phUp {
		c.sendReopen(s, write)
	}
}

// settleStream settles both roles of stream S (settleRole).  For each role not
// open on the connection: when no holder holds the stream through the role
// and nothing out could answer it, the role lapses; when a holder holds it
// and nothing out could answer it, the x2cli library reopens it.
func (c *X2cli) settleStream(s *stream) {
	for _, write := range []bool{true, false} {
		c.settleRole(s, write, c.couldAnswerQ(s, write))
	}
}

// roleIdx returns the index of the write role (WRITE) or the read role in a
// per-role pair: 1 or 0.
func roleIdx(write bool) int {
	if write {
		return 1
	}
	return 0
}

// reopenOutQ says whether a reopen of the write role (WRITE) or the read role
// of stream S is out.
func (c *X2cli) reopenOutQ(s *stream, write bool) bool {
	return s.reopening[roleIdx(write)] > 0
}

// couldAnswerAnyQ says whether an open or a reopen that could answer stream S
// in either role has not ended.
func (c *X2cli) couldAnswerAnyQ(s *stream) bool {
	return c.nanswer[0]+c.nanswer[1]+s.reopening[0]+s.reopening[1] > 0
}

// closeOutQ says whether a close of stream S is out on the connection.
func (c *X2cli) closeOutQ(s *stream) bool {
	for _, o := range c.closeOut {
		if handleStream(o.key) == handleStream(s.key) {
			return true
		}
	}
	return false
}

// tidy runs after every input.  A held stream that nothing holds (no open, no
// owed close that still holds a role) and that nothing out could answer is
// forgotten.  On a logged-in connection, the x2cli library first closes it when
// the gateway holds it open and no close of it is out; a stream the gateway
// does not hold is dropped without a close.  While no connection is logged in,
// a stream that still has a role waits for the login, which settles its roles,
// unless the app's release left it unheld: that settles it at once.  Only the
// streams whose holds changed since the last tidy (touch) are looked at, or
// every stream when something they all depend on changed (dirtyAll): a tidy of
// every stream after every input would cost each frame the streams held.
func (c *X2cli) tidy() {
	todo := c.dirty
	if c.dirtyAll {
		todo = append([]*stream(nil), c.streams...)
	}
	c.dirty = nil
	c.dirtyAll = false
	for _, s := range todo {
		s.dirty = false
	}
	for _, s := range todo {
		if s.held && c.tidyWaitQ(s) {
			c.wait(s)
		}
		if s.held && c.tidyDueQ(s) {
			if c.phase == phUp && s.gwOpen && !c.closeOutQ(s) {
				c.sendClose(s.key, s.handle, s.gwLast)
			}
			c.forget(s)
		}
	}
	// forget touches only the stream it forgets
	for _, s := range c.dirty {
		s.dirty = false
	}
	c.dirty = nil
	if c.check {
		for _, s := range c.streams {
			if c.tidyDueQ(s) {
				panic("x2cli: tidy skipped a stream that was due one")
			}
		}
	}
	c.released = false
}

// tidyDueQ says whether tidy forgets held stream S now: nothing holds it and
// nothing out could answer it, and a connection is logged in, the app's
// release left it unheld, or it has no role left to wait for the login with.
func (c *X2cli) tidyDueQ(s *stream) bool {
	unheld := len(s.holders) == 0 && !(s.closeOwed && (s.write || s.read)) && !c.couldAnswerAnyQ(s)
	return unheld && (c.phase == phUp || c.released || (!s.write && !s.read))
}

// tidyWaitQ says whether held stream S waits for tidy only because an open of
// the app that has not ended could answer it.
func (c *X2cli) tidyWaitQ(s *stream) bool {
	unheld := len(s.holders) == 0 && !(s.closeOwed && (s.write || s.read))
	return unheld && s.reopening[0]+s.reopening[1] == 0 && c.nanswer[0]+c.nanswer[1] > 0
}

// touch lists stream S for the next tidy: its holds, its roles or what could
// answer it changed.
func (c *X2cli) touch(s *stream) {
	if !s.dirty {
		s.dirty = true
		c.dirty = append(c.dirty, s)
	}
	if !s.unsettled {
		s.unsettled = true
		c.unsettled = append(c.unsettled, s)
	}
}

// wait lists stream S as waiting for the end of the app's opens (waiting).
func (c *X2cli) wait(s *stream) {
	if !s.waiting {
		s.waiting = true
		c.waiting = append(c.waiting, s)
	}
}

// settleTouched settles every held stream listed since the last settle
// (touch), in the order the streams were first answered, as a settle of
// every stream would: no other stream's holds, roles or answerers changed,
// so a settle of it would do nothing.  An app's open ending one at a time
// after another would otherwise cost the square of the streams held.
func (c *X2cli) settleTouched() {
	todo := c.unsettled
	c.unsettled = nil
	for _, s := range todo {
		s.unsettled = false
	}
	sort.Slice(todo, func(i, j int) bool { return todo[i].ord < todo[j].ord })
	for _, s := range todo {
		if s.held {
			c.settleStream(s)
		}
	}
	if c.check {
		for _, s := range c.streams {
			for _, write := range []bool{true, false} {
				if c.settleDueQ(s, write) {
					panic("x2cli: a settle skipped a stream that was due one")
				}
			}
		}
	}
}

// settleDueQ says whether settleRole would act on the write role (WRITE) or
// the read role of held stream S: the role is not open on the connection,
// nothing out could answer it, and it lapses or is opened again.
func (c *X2cli) settleDueQ(s *stream, write bool) bool {
	idle := !s.liveQ(write) && !c.couldAnswerQ(s, write)
	return idle && ((!s.needQ(write) && s.roleQ(write)) || (s.needQ(write) && c.phase == phUp))
}

// reopenEnd takes the end of the x2cli library's reopen O, which the app does
// not hear. A refused reopen settles its refusal (refusal), and so does one
// that ends without an answer or an error, whose holders first hear it as a
// refusal.  A refused write reopen drops the sync the app owes, and the app's
// close that waited behind that sync goes out at the end (resend).  Then the
// roles are settled as at the end of any open (settleTouched).
func (c *X2cli) reopenEnd(o *reopenReq, msg *x2.GUEndRequestMsg) {
	c.reopens.Remove(c.reopenBy[o.id])
	delete(c.reopenBy, o.id)
	s := o.s
	s.reopening[roleIdx(o.write)]--
	c.touch(s)
	if !o.answered && !o.heard && s.held {
		// an end with no answer and no error is a refusal too, told to the
		// role's holders here: reopening again would loop for as long as the
		// gateway answers with nothing
		o.reason = x2.Reason{Value: x2.Reason_Bad_stream_name}
		o.text = append([]byte(nil), msg.Text...)
		c.tellRefusal(o, o.reason, o.text)
		o.refused = true
	}
	if !o.answered {
		o.answered = true
		s.nreopen--
	}
	if o.refused && s.held {
		c.refusal(s, o.write, true, o.reason, o.text)
	}
	// the fetch waits for the read reopen's end; a refused write reopen drops
	// the owed sync, so the close behind it goes out now (resend)
	if s.held {
		c.resend(s)
	}
	// the end settles its own stream, and every other one whose holds changed
	// since the last settle
	c.touch(s)
	c.settleTouched()
}

// refusal settles a refused reopen of the write role (WRITE) or the read role
// of stream S, for REASON with TEXT: every open that held S through the role
// lets go of it, the role ends, and an owed close that held nothing else is
// complete.  A refused write role ends the owed sync with the refusal's reason.
// A refused read role leaves no read holder, so the stream's fetch ends
// (abandonFetches); UP says whether a connection is logged in to abort it on.
func (c *X2cli) refusal(s *stream, write bool, up bool, reason x2.Reason, text []byte) {
	for _, r := range append([]*openReq(nil), s.holders...) {
		if writeModeQ(r.mode) == write {
			c.release(s, r)
		}
	}
	c.gwAct(s)
	if write {
		c.endWrite(s, reason, text)
	} else {
		c.dropRole(s, write)
	}
	c.closeDone(s)
	if !write {
		c.abandonFetches(s, up)
	}
}

// release lets open R go of stream S.  The app owns R's id until its
// CloseOpen, so R stays even when it holds no stream any more.
func (c *X2cli) release(s *stream, r *openReq) {
	for i, x := range s.holders {
		if x == r {
			s.holders = append(s.holders[:i], s.holders[i+1:]...)
			break
		}
	}
	c.touch(s)
	for i, x := range r.streams {
		if x == s {
			r.streams = append(r.streams[:i], r.streams[i+1:]...)
			break
		}
	}
}

// endFetches ends every fetch on KEY that is not out with UAFetchEndMsg and
// RETCODE.
func (c *X2cli) endFetches(key x2.StreamId, retcode int32) {
	if f := c.fetchAt[key]; f != nil && !f.out {
		c.dropFetch(f)
		c.tell(&x2.UAFetchEndMsg{RequestId: f.id, Retcode: retcode})
	}
}

// fetchEnd takes the end MSG of fetch F, and the app hears UAFetchEndMsg with
// the gateway's retcode and text.  The end of a range delivered and the answer
// to an abort look alike.  When the abort is out and the end has retcode 0, the
// end is the fetch's own, and the abort's answer, a second end, is withheld.
func (c *X2cli) fetchEnd(f *fetch, msg *x2.GUEndRequestMsg) {
	if f.abort && msg.Retcode == 0 {
		c.withheld = append(c.withheld, f.id)
	}
	c.dropFetch(f)
	if f.gone {
		return
	}
	c.tell(&x2.UAFetchEndMsg{RequestId: f.id, Retcode: msg.Retcode, Text: msg.Text})
}

// abandonFetches ends every fetch on stream S for the app with UAFetchEndMsg
// retcode 1.  A fetch out on a logged-in connection (UP) is aborted on the
// gateway, and its records and its end, which may still arrive, are dropped;
// any other is forgotten.
func (c *X2cli) abandonFetches(s *stream, up bool) {
	if f := c.fetchAt[s.key]; f != nil && !f.gone {
		if f.out && up {
			if !f.abort {
				f.abort = true
				c.send(&x2.UGEndRequestMsg{RequestId: f.id})
			}
			f.gone = true
		} else {
			c.dropFetch(f)
		}
		c.tell(&x2.UAFetchEndMsg{RequestId: f.id, Retcode: 1})
	}
}

// dropFetch forgets fetch F.
func (c *X2cli) dropFetch(f *fetch) {
	delete(c.fetchBy, f.id)
	if c.fetchAt[f.key] == f {
		delete(c.fetchAt, f.key)
	}
	for i, x := range c.fetches {
		if x == f {
			c.fetches = append(c.fetches[:i], c.fetches[i+1:]...)
			return
		}
	}
}

// tellRefusal tells the refusal of reopen O, for REASON with TEXT, to every
// holder of the refused role: each write open as UAWriteEndMsg why 2, each read
// open as UAGwErrorMsg under its id, and the owed close, when it holds the
// role, as UAGwErrorMsg under the default id, each naming the stream.
func (c *X2cli) tellRefusal(o *reopenReq, reason x2.Reason, text []byte) {
	if o.write {
		c.tellWriteEnd(o.s, x2.UAWriteEndMsg_why_refused, x2.Closereason{}, reason, text)
	} else {
		for _, r := range o.s.holders {
			if !writeModeQ(r.mode) {
				c.tell(&x2.UAGwErrorMsg{RequestId: r.id, StreamId: o.s.key, Reason: reason, Text: text})
			}
		}
	}
	if o.s.closeOwed && o.s.roleQ(o.write) {
		c.tell(&x2.UAGwErrorMsg{RequestId: defaultId(), StreamId: o.s.key, Reason: reason, Text: text})
	}
}

// cError implements CError: an error, which the app hears as UAGwErrorMsg every
// time.  On a connect that is out, the default id with Bad_signature or
// Bad_filesystem refuses the connect, and the x2cli library ends for that
// reason. Under the app's open it refuses one stream or the whole open, and the
// open's end follows. Under a reopen it refuses the role, which every holder of
// the role hears, and the role goes at the reopen's end; with Request_timeout it
// refuses nothing and reaches no one, and the reopen's end opens the role
// again.  Under a released open
// it is dropped. Under a fetch it is the fetch's own end, and an abort that is
// out is answered after it.  Under the default id with a sync out it refuses a
// sync out, a stray first, whose refusal is dropped; an owed sync it refuses
// ends.  Any other error the x2cli library reports and goes on.
func (c *X2cli) cError(msg *x2.GUErrorMsg) {
	gwerr := x2.UAGwErrorMsg{RequestId: msg.RequestId, StreamId: nullStream(), Reason: msg.Reason, Text: msg.Text}
	if MetricIdQ(msg.RequestId) && msg.RequestId.ProcId == c.cfg.ProcId {
		// a refusal of a metric definition, live or retired: the app hears it under the
		// definition's id, and it ends neither the client nor a checkpoint
		c.tell(&gwerr)
		return
	}
	if c.phase == phConnect && msg.RequestId.ProcId.Value == 0 {
		switch msg.Reason.Value {
		case x2.Reason_Bad_signature, x2.Reason_Bad_filesystem:
			c.tell(&gwerr)
			c.end(msg.Reason.Value)
			return
		}
	}
	if o := c.reopenFind(msg.RequestId); o != nil && msg.Reason.Value == x2.Reason_Request_timeout {
		// the reopen timed out, as one does while a restarted cluster's
		// partitions are still opening: the role stays, the app hears
		// nothing, and the reopen's end reopens the role again
		o.heard = true
		return
	}
	if o := c.reopenFind(msg.RequestId); o != nil {
		o.heard = true
		o.refused = true
		o.reason = msg.Reason
		o.text = append([]byte(nil), msg.Text...)
		c.tellRefusal(o, msg.Reason, msg.Text)
		return
	}
	if r := c.openFind(msg.RequestId); r != nil && r.closing {
		// the app released the open, and its id is gone
		return
	}
	if f := c.fetchFind(msg.RequestId); f != nil && f.out {
		// the fetch's own end; an abort that is out is answered after it
		if f.abort {
			c.withheld = append(c.withheld, f.id)
		}
		c.dropFetch(f)
		if !f.gone {
			c.tell(&gwerr)
		}
		return
	}
	if msg.RequestId == defaultId() && len(c.syncOut) > 0 {
		// a sync refused, which names no stream.  The gateway refuses a sync
		// only where the session lost its write member by a close already
		// told, so the refusal is spent on the oldest stray, and told to
		// nobody; with no stray out it is spent on the oldest sync out
		i := 0
		for i < len(c.syncOut) && !c.syncOut[i].stray {
			i++
		}
		if i == len(c.syncOut) {
			i = 0
		}
		o := c.syncOut[i]
		c.syncOut = append(c.syncOut[:i], c.syncOut[i+1:]...)
		if o.stray {
			return
		}
		// the refusal answers the owed sync: it ends, and the app may sync
		// again
		c.endSync(o.s, x2.UASyncEndMsg_why_refused, msg.Reason, msg.Text)
		return
	} else if c.cliIdQ(msg.RequestId) {
		gwerr.RequestId = defaultId()
	}
	c.tell(&gwerr)
}

// cPubcredit implements CPubcredit: a pubcredit limit for a partition of this
// connection.  The first one makes the grant, with that limit as its window.  A
// later one raises the limit, which never falls, and every stream on the
// partition refused for room hears UAPubRoomMsg, in the order it was refused.
func (c *X2cli) cPubcredit(msg *x2.GUPubcreditMsg) {
	part := msg.StreamId.Part()
	cr := c.credit[part]
	if cr == nil {
		c.credit[part] = &credit{limit: msg.Maxbyte, window: msg.Maxbyte}
		return
	}
	if msg.Maxbyte <= cr.limit {
		return
	}
	cr.limit = msg.Maxbyte
	cr.asked = false
	keep := c.room[:0]
	for _, s := range c.room {
		if s.handle.Part() == part {
			c.tell(&x2.UAPubRoomMsg{StreamId: s.key})
		} else {
			keep = append(keep, s)
		}
	}
	c.room = keep
}

// cSync implements CSync: a sync answer, which names its stream and carries no
// request id.  The gateway keeps the order of one stream's syncs, which pass
// the same partition barrier, and answers syncs on different streams in any
// order.  So the answer is spent on the oldest sync out on its stream, whose
// stream hears UASyncEndMsg why 0 with the eof; a stray's answer is
// dropped.  An answer when no sync of the stream is out breaks the protocol.
func (c *X2cli) cSync(msg *x2.GUSyncMsg) {
	key := handleStream(msg.StreamId)
	i := 0
	for i < len(c.syncOut) && handleStream(c.syncOut[i].s.key) != key {
		i++
	}
	if i == len(c.syncOut) {
		c.end(x2.Reason_Protocol_error)
		return
	}
	o := c.syncOut[i]
	c.syncOut = append(c.syncOut[:i], c.syncOut[i+1:]...)
	s := o.s
	if !o.stray && s.held && s.syncOwed && s.syncSent {
		s.syncOwed = false
		s.syncSent = false
		c.tell(&x2.UASyncEndMsg{StreamId: s.key, Eof: msg.Eof, Why: x2.UASyncEndMsg_why_answered})
	}
}

// cClose implements CClose: a close, which names the stream and no request.
// Reason userreq answers a close the x2cli library sent, and the app hears
// UAClosedMsg, after the end of a sync the close took.  An answer when no close
// of the stream is out breaks the protocol.  Any other reason is the gateway
// ending a role on its own (gwTakeAway).  A fetch on a stream the x2cli library
// forgets goes on while the connection lasts.
func (c *X2cli) cClose(msg *x2.GUCloseStreamMsg) {
	key := handleStream(msg.StreamId)
	if msg.Reason.Value == x2.Closereason_userreq {
		var out *closeOut
		for i, o := range c.closeOut {
			if handleStream(o.key) == key {
				out = o
				c.closeOut = append(c.closeOut[:i], c.closeOut[i+1:]...)
				break
			}
		}
		if out == nil {
			c.end(x2.Reason_Protocol_error)
			return
		}
		for _, s := range c.streams {
			if handleStream(s.key) == key {
				// every hold ends, and the gateway holds the stream no more
				for len(s.holders) > 0 {
					c.release(s, s.holders[0])
				}
				c.dropRole(s, true)
				c.dropRole(s, false)
				s.gwOpen = false
				s.closeOwed = false
				s.closeSent = false
			}
		}
		if !out.quiet {
			c.tell(&x2.UAClosedMsg{StreamId: key, Reason: msg.Reason})
		}
		return
	}
	for _, s := range append([]*stream(nil), c.streams...) {
		if handleStream(s.key) == key {
			c.gwTakeAway(s, msg.Reason)
		}
	}
}

// gwTakeAway takes the gateway's own close of held stream S for REASON.  Each
// write holder hears UAWriteEndMsg when the close ends the write role, and the
// owed sync ends with the role.  After a preempt the gateway holds the stream
// open no more.  When the x2cli library holds a role on it, the preempt ends
// every hold and both roles, and the app hears UAClosedMsg.  Revoked, deleted
// and partclose end the write role and the write holds when the x2cli library
// holds the write role, and readers keep reading.  A close that ends the last
// hold completes the app's owed close (closeDone), and the userreq answer of a
// close that was out still comes.
func (c *X2cli) gwTakeAway(s *stream, reason x2.Closereason) {
	if reason.Value == x2.Closereason_preempted {
		// the gateway drops the stream whatever the x2cli library holds, so a stream
		// answered with no role is no longer open there either
		s.gwOpen = false
		if !s.write && !s.read {
			return
		}
		if s.write {
			c.tellWriteEnd(s, x2.UAWriteEndMsg_why_closed, reason, x2.Reason{}, nil)
		}
		for len(s.holders) > 0 {
			c.release(s, s.holders[0])
		}
		c.dropRole(s, true)
		c.dropRole(s, false)
		c.gwAct(s)
		c.closeDone(s)
		c.tell(&x2.UAClosedMsg{StreamId: s.key, Reason: reason})
		return
	}
	if !s.write {
		return
	}
	c.tellWriteEnd(s, x2.UAWriteEndMsg_why_closed, reason, x2.Reason{}, nil)
	for _, r := range append([]*openReq(nil), s.holders...) {
		if writeModeQ(r.mode) {
			c.release(s, r)
		}
	}
	c.gwAct(s)
	c.endWrite(s, x2.Reason{}, nil)
	s.handle = s.key
	c.closeDone(s)
}

// tellWriteEnd tells each open that holds stream S through the write role
// that the role ended: UAWriteEndMsg for WHY, with the gateway's CLOSEREASON or
// REASON and TEXT, in the order the opens answered.
func (c *X2cli) tellWriteEnd(s *stream, why uint8, closereason x2.Closereason, reason x2.Reason, text []byte) {
	for _, r := range s.holders {
		if writeModeQ(r.mode) {
			c.tell(&x2.UAWriteEndMsg{RequestId: r.id, StreamId: s.key, Why: why, Closereason: closereason, Reason: reason, Text: text})
		}
	}
}

// forget ends the x2cli library's hold on stream S: it is not opened again, and
// a publish, sync or close of it is refused.  Every open lets go of it.  A
// fetch on it that is not out ends at once with retcode 1, and one out goes on
// while the connection lasts.
func (c *X2cli) forget(s *stream) {
	// both roles end with the stream, so a sync out on it becomes a stray
	c.dropRole(s, true)
	c.dropRole(s, false)
	s.held = false
	c.endFetches(s.key, 1)
	delete(c.streamBy, s.key)
	for i, x := range c.streams {
		if x == s {
			c.streams = append(c.streams[:i], c.streams[i+1:]...)
			break
		}
	}
	for i, x := range c.room {
		if x == s {
			c.room = append(c.room[:i], c.room[i+1:]...)
			break
		}
	}
	for len(s.holders) > 0 {
		c.release(s, s.holders[0])
	}
}

// forgetOpen forgets the app's open R, so its id is free again.
func (c *X2cli) forgetOpen(r *openReq) {
	if !r.ended {
		c.endOpen(r)
	}
	delete(c.openBy, r.id)
	for i, x := range c.opens {
		if x == r {
			c.opens = append(c.opens[:i], c.opens[i+1:]...)
			return
		}
	}
}

// cAck implements CAck: an ack.  One under proc 0 refuses a Seqmsg, and the app
// hears UARejectedMsg with the refused seqno; the gateway's eof stays below it,
// so the write role's next position falls back to it.  One under the app's id
// answers its PublishAck: Success is UAAckedMsg with the positions the
// messages took, and any other reason is UARejectedMsg with beg 0.
func (c *X2cli) cAck(msg *x2.GUAckMsg) {
	key := handleStream(msg.StreamId)
	switch {
	case msg.RequestId.ProcId.Value == 0:
		if msg.Reason.Value != x2.Reason_Success {
			if s := c.heldStream(key); s != nil && msg.BegSeq < s.next {
				s.next = msg.BegSeq
			}
			c.tell(&x2.UARejectedMsg{RequestId: msg.RequestId, StreamId: key, Beg: msg.BegSeq, Reason: msg.Reason})
		}
	case msg.Reason.Value == x2.Reason_Success:
		// a publish with an ack leaves the write role's next position alone:
		// the gateway's counter of sequenced publishes, which the position
		// follows, moves only on an accepted Seqmsg
		c.tell(&x2.UAAckedMsg{RequestId: msg.RequestId, StreamId: key, Beg: msg.BegSeq, End: msg.EndSeq})
	default:
		c.tell(&x2.UARejectedMsg{RequestId: msg.RequestId, StreamId: key, Reason: msg.Reason})
	}
}

// cTxn implements CTxn: a record, which carries no request id.  Each fetch out
// whose stream id is the record's partition, stream or lane takes the record
// when the record covers the fetch's position consumed on that axis.  The app
// hears UARecordsMsg with the fetch's id, the whole Txnmsg FRAME, and skip, the
// leading messages of the record the fetch already delivered, and the position
// moves past the record.  A fetch whose range is delivered takes
// nothing more.  A record no fetch takes is dropped: a copy
// of one already delivered, or the copy a fetch on another axis asked for.
func (c *X2cli) cTxn(msg *x2.Txnmsg, frame []byte) {
	// a record reaches the app with the app's own type numbers
	c.appmsgInTxn(msg.Payload)
	nmsg := uint64(msg.Nmsg)
	if nmsg == 0 {
		nmsg = 1
	}
	for _, f := range c.fetches {
		if !f.out || f.gone {
			continue
		}
		pos, ok := AxisPos(f.key, msg)
		if ok && f.consumed < f.end && pos <= f.consumed && f.consumed < pos+nmsg {
			c.tell(&x2.UARecordsMsg{RequestId: f.id, Skip: uint32(f.consumed - pos), Txnmsg: frame})
			f.consumed = pos + nmsg
		}
	}
}

// AxisPos returns the position of record MSG on the axis KEY names, and false
// when the record is not in KEY's container.  An id with a lane and no stream
// names a lane, an id with a stream names that stream, and an id with neither
// names its partition.
func AxisPos(key x2.StreamId, msg *x2.Txnmsg) (uint64, bool) {
	id := msg.StreamId
	if id.Part() != key.Part() {
		return 0, false
	}
	switch {
	case key.Lane() != laneNone:
		ok := id.Lane() == key.Lane() && (key.Stream() == streamNone || id.Stream() == key.Stream())
		return msg.LaneSeq.Value, ok
	case key.Stream() != streamNone:
		return msg.StreamSeq.Value, id.Stream() == key.Stream()
	default:
		return msg.PartSeq.Value, true
	}
}

// cGap implements CGap: [beg, end) under a fetch's id holds no record for its
// reader, since retention freed it or the reader may not read its keys.  The app
// hears UAGapMsg, and a position consumed inside the gap moves to its end.  A
// gap under an id the x2cli library carries no fetch for breaks the protocol.
func (c *X2cli) cGap(msg *x2.GapMsg) {
	f := c.fetchFind(msg.RequestId)
	if f == nil || !f.out {
		c.end(x2.Reason_Protocol_error)
		return
	}
	if f.gone {
		return
	}
	c.tell(&x2.UAGapMsg{RequestId: f.id, StreamId: msg.StreamId, Beg: msg.Beg.Value, End: msg.End.Value})
	if msg.Beg.Value <= f.consumed && f.consumed < msg.End.Value {
		f.consumed = msg.End.Value
	}
}

// -----------------------------------------------------------------------------
// The app's requests

// appIdRefusal checks the app's request id ID: an id of proc 0 or at or above
// 2^40 is reserved (why 6), and an id the x2cli library holds an open or a
// fetch under is in use (why 5).  It returns the refusal, or nil.
func (c *X2cli) appIdRefusal(id x2.RequestId) *Refusal {
	switch {
	case !appIdOkQ(id):
		return refuse(x2.Refusal_why_reserved, 0)
	case c.idHeldQ(id):
		return refuse(x2.Refusal_why_in_use, 0)
	}
	return nil
}

// idHeldQ says whether the x2cli library holds an open or a fetch under ID.
func (c *X2cli) idHeldQ(id x2.RequestId) bool {
	return c.openBy[id] != nil || c.fetchFind(id) != nil
}

// Open opens every stream NAME selects, in MODE, an x2 Openmode, under the
// append replica tag REPLICA, under the app's request id ID (lib_x2cli's
// OpenStream).  A REPLICA of 0 goes out as 'A'.  The open goes out at once when
// a connection is logged in, and at the next login otherwise.  The gateway
// answers each stream with UAOpenedMsg, and UAOpenEndMsg ends the open.  The
// x2cli library holds each stream the open answered until the app closes it or
// the gateway does, and opens it again after a lost connection.
func (c *X2cli) Open(id x2.RequestId, mode, replica uint8, name string) *Refusal {
	defer c.tidy()
	if !c.runningQ() {
		return refuse(x2.Refusal_why_not_running, 0)
	}
	if r := c.appIdRefusal(id); r != nil {
		return r
	}
	r := &openReq{id: id, mode: mode, replica: replica, name: []byte(name)}
	c.opens = append(c.opens, r)
	c.openBy[r.id] = r
	c.nanswer[roleIdx(writeModeQ(r.mode))]++
	if c.loggedInQ() {
		c.sendOpen(r)
	}
	return nil
}

// CloseOpen ends the app's open ID (lib_x2cli's CloseOpen).  The open lets go
// of every stream it holds, and the x2cli library forgets it, or keeps it until
// its end when the gateway has not ended it; until then it counts as an open
// that could answer, and its end sends no UAOpenEndMsg.  The release changes no
// role.  A stream nothing holds any more is closed once nothing out could
// answer it (tidy), and the app hears UAClosedMsg.
func (c *X2cli) CloseOpen(id x2.RequestId) *Refusal {
	defer c.tidy()
	if !c.runningQ() {
		return refuse(x2.Refusal_why_not_running, 0)
	}
	if !appIdOkQ(id) {
		return refuse(x2.Refusal_why_reserved, 0)
	}
	r := c.openBy[id]
	if r == nil || r.closing {
		return refuse(x2.Refusal_why_unknown, 0)
	}
	// the release is the app's act on every stream the open answered, even one
	// whose hold a gateway close already removed
	for _, s := range r.seen {
		s.gwLast = false
	}
	c.nact++
	r.relAt = c.nact
	for len(r.streams) > 0 {
		c.release(r.streams[0], r)
	}
	c.released = true
	if !c.loggedInQ() {
		// tidy then settles every unheld stream, not only this open's
		c.dirtyAll = true
	}
	if r.out {
		r.closing = true
	} else {
		c.forgetOpen(r)
	}
	return nil
}

// sendClose sends a close of the stream KEY, under its write handle HANDLE and
// an id of the x2cli library's, and counts it out, QUIET when the app is not to
// hear its answer.
func (c *X2cli) sendClose(key, handle x2.StreamId, quiet bool) {
	c.closeOut = append(c.closeOut, &closeOut{key: key, quiet: quiet})
	c.send(&x2.UGCloseStreamMsg{RequestId: c.cliId(), StreamId: handle})
}

// CloseStream closes held stream SID (lib_x2cli's CloseStream).  The close is
// owed until the gateway answers it, and holds the stream through every role
// the x2cli library holds meanwhile.  It goes out at once when the gateway
// holds the stream open on the connection, and with the stream's first answer
// otherwise (WClose).  The app's owed sync of the stream, made before this
// close, goes out first, so the close waits behind a sync that waits for the
// write role to open (syncWaitQ, resend).  The gateway answers once every
// publish sent before it is sequenced, and the app hears UAClosedMsg userreq.
// A second close while one is owed is in use.
func (c *X2cli) CloseStream(sid x2.StreamId) *Refusal {
	defer c.tidy()
	if !c.runningQ() {
		return refuse(x2.Refusal_why_not_running, 0)
	}
	s := c.heldStream(sid)
	switch {
	case s == nil:
		return refuse(x2.Refusal_why_unknown, 0)
	case s.closeOwed:
		return refuse(x2.Refusal_why_in_use, 0)
	}
	s.closeOwed = true
	s.gwLast = false
	c.resend(s)
	return nil
}

// wClose implements WClose for held stream S, open on the connection: the close
// goes out under its write handle.
func (c *X2cli) wClose(s *stream) {
	s.closeSent = true
	c.sendClose(s.key, s.handle, false)
	// the app's close answers its acts on the stream so far, so a close the
	// x2cli library sends after it, of the stream a late answer opened again,
	// is quiet
	c.gwAct(s)
}

// writerRefusal checks that held stream SID takes a publish: the x2cli library
// holds it and its write role, no close of it is owed or out, and the write
// role is open on a logged-in connection.  It returns the stream, or the
// refusal of a publish whose first record is SEQ.
func (c *X2cli) writerRefusal(sid x2.StreamId, seq uint64) (*stream, *Refusal) {
	s := c.heldStream(sid)
	switch {
	case s == nil:
		return nil, refuse(x2.Refusal_why_unknown, seq)
	case !s.write:
		return nil, refuse(x2.Refusal_why_read_only, seq)
	case s.closeOwed || !s.wopen || c.closeOutQ(s):
		// a close out takes every role when the gateway handles it
		return nil, refuse(x2.Refusal_why_not_open, seq)
	}
	return s, nil
}

// roomQ says whether a publish of N wire bytes fits the pubcredit of PART: the
// connection holds no grant there, the count plus N stays within the limit, or
// N is larger than the window, which no limit would admit.
func (c *X2cli) roomQ(part uint16, n uint64) bool {
	cr := c.credit[part]
	return !c.cfg.Pubcredit || cr == nil || cr.count+n <= cr.limit || n > cr.window
}

// spend counts a publish of N bytes on partition PART of write handle HANDLE.
// When the count plus another N would pass the limit, the x2cli library
// reports the count ahead of the publish, once per limit.
func (c *X2cli) spend(part uint16, handle x2.StreamId, n uint64) {
	cr := c.credit[part]
	if !c.cfg.Pubcredit || cr == nil {
		return
	}
	cr.count += n
	if cr.count+n > cr.limit && !cr.asked {
		cr.asked = true
		c.send(&x2.UGPubcreditMsg{StreamId: partOf(handle), Nbyte: cr.count})
	}
}

// stall reports, once per limit, that a publish on stream S does not fit, and
// marks S to hear UAPubRoomMsg when the limit rises.
func (c *X2cli) stall(s *stream) {
	part := s.handle.Part()
	if cr := c.credit[part]; cr != nil && !cr.asked {
		cr.asked = true
		c.send(&x2.UGPubcreditMsg{StreamId: partOf(s.handle), Nbyte: cr.count})
	}
	for _, x := range c.room {
		if x == s {
			return
		}
	}
	c.room = append(c.room, s)
}

// Publish publishes the records of PAYLOAD on writer SID, record k at seqno SEQ
// + k (lib_x2cli's PublishSeqmsg), and sends each (WPublish).  A record is one
// amc frame, and the frames lie back to back.  The whole publish is refused
// when the stream takes none (writerRefusal), when the payload does not split
// into whole frames (why 3), and when its first record lies past the write
// role's next position, which would leave a gap behind a reopen the producer
// has not replayed from (why 8).  The first record pubcredit has no room for is
// refused why 4, naming its seqno, and the records after it do not go out; the
// app hears UAPubRoomMsg when there is room again.
func (c *X2cli) Publish(sid x2.StreamId, seq uint64, payload []byte) *Refusal {
	defer c.tidy()
	// a publish refused whole names its first record, SEQ, since none of its
	// records went out
	if !c.runningQ() {
		return refuse(x2.Refusal_why_not_running, seq)
	}
	if !wholeFramesQ(payload) {
		return refuse(x2.Refusal_why_unknown, seq)
	}
	s, r := c.writerRefusal(sid, seq)
	if r != nil {
		return r
	}
	if seq > s.next {
		return refuse(x2.Refusal_why_past_next, seq)
	}
	if !c.appmsgOutQ(payload) {
		return refuse(x2.Refusal_why_unsettled, seq)
	}
	// the app's messages leave with the cluster's type numbers
	payload = c.appmsgOut(payload)
	for len(payload) > 0 {
		ln := int(binary.LittleEndian.Uint32(payload[4:]))
		if !c.wPublish(s, seq, payload[:ln]) {
			c.stall(s)
			return refuse(x2.Refusal_why_no_room, seq)
		}
		seq++
		payload = payload[ln:]
	}
	return nil
}

// wholeFramesQ says whether PAYLOAD splits into whole amc frames, back to back.
func wholeFramesQ(payload []byte) bool {
	for len(payload) > 0 {
		if len(payload) < 8 {
			return false
		}
		ln := int(binary.LittleEndian.Uint32(payload[4:]))
		if ln < 8 || ln > len(payload) {
			return false
		}
		payload = payload[ln:]
	}
	return true
}

// wPublish implements WPublish for open writer S: record REC goes out at the
// seqno SEQ the app gave it, as one Seqmsg on the write handle with the
// config's proc id as its source and the time of the last tick, and the x2cli
// library keeps no copy.  It returns false, sending nothing, when
// pubcredit has no room for the record.
func (c *X2cli) wPublish(s *stream, seq uint64, rec []byte) bool {
	msg := x2.Seqmsg{
		StreamId:  s.handle,
		Seq:       algo.SeqType{Value: seq},
		Src:       c.cfg.ProcId,
		Timestamp: algo.UnTime{Value: int64(c.now)},
		Payload:   rec,
	}
	n := uint64(msg.Size())
	part := s.handle.Part()
	if !c.roomQ(part, n) {
		return false
	}
	c.spend(part, s.handle, n)
	c.send(&msg)
	if seq+1 > s.next {
		s.next = seq + 1
	}
	return true
}

// PublishAck publishes the messages of PAYLOAD on writer SID with an ack, under
// the app's request id ID (lib_x2cli's PubWrite of a UGPubMsg): the gateway
// numbers them.  One UGPubMsg goes out, which pubcredit takes as a whole or not
// at all.  The x2cli library keeps no record of it, and the gateway's answer
// reaches the app as UAAckedMsg or UARejectedMsg.  An answer the connection
// takes with it never comes.
func (c *X2cli) PublishAck(id x2.RequestId, sid x2.StreamId, payload []byte) *Refusal {
	defer c.tidy()
	if !c.runningQ() {
		return refuse(x2.Refusal_why_not_running, 0)
	}
	if !appIdOkQ(id) {
		return refuse(x2.Refusal_why_reserved, 0)
	}
	s, r := c.writerRefusal(sid, 0)
	if r != nil {
		return r
	}
	if !c.appmsgOutQ(payload) {
		return refuse(x2.Refusal_why_unsettled, 0)
	}
	// the app's messages leave with the cluster's type numbers
	payload = c.appmsgOut(payload)
	pub := x2.UGPubMsg{
		From:      c.cfg.ProcId,
		RequestId: id,
		StreamId:  s.handle,
		Timestamp: algo.UnTime{Value: int64(c.now)},
		Record:    payload,
	}
	n := uint64(pub.Size())
	part := s.handle.Part()
	if !c.roomQ(part, n) {
		c.stall(s)
		return refuse(x2.Refusal_why_no_room, 0)
	}
	c.spend(part, s.handle, n)
	c.send(&pub)
	return nil
}

// Sync asks where held writer SID's stream ends once every publish sent before
// it is sequenced (lib_x2cli's Sync).  It goes out at once when the stream is
// open on the connection, and when it opens again otherwise (WSync).  One sync
// per stream is owed at a time, and each one the x2cli library takes ends once,
// with UASyncEndMsg.
func (c *X2cli) Sync(sid x2.StreamId) *Refusal {
	defer c.tidy()
	if !c.runningQ() {
		return refuse(x2.Refusal_why_not_running, 0)
	}
	s := c.heldStream(sid)
	switch {
	case s == nil:
		return refuse(x2.Refusal_why_unknown, 0)
	case s.syncOwed:
		return refuse(x2.Refusal_why_in_use, 0)
	case !s.write:
		return refuse(x2.Refusal_why_read_only, 0)
	case s.closeOwed || c.closeOutQ(s):
		return refuse(x2.Refusal_why_not_open, 0)
	}
	s.syncOwed = true
	if s.wopen {
		c.wSync(s)
	}
	return nil
}

// wSync implements WSync for held stream S, open on the connection: the sync
// goes out under its write handle, and its answer reaches the app as
// UASyncEndMsg why 0.
func (c *X2cli) wSync(s *stream) {
	s.syncSent = true
	c.syncOut = append(c.syncOut, &syncOut{s: s})
	c.send(&x2.UGSyncMsg{StreamId: s.handle})
}

// Fetch reads the positions [BEG, END) of held stream, partition or lane SID,
// an id a UAOpenedMsg gave, under the app's request id ID, with the acklevel
// and hdronly of FLAGS (lib_x2cli's Fetch).  An END of 2^64-1 reads the live
// tail and never ends.  The fetch goes out at once when the stream is open on
// the connection, and when the stream opens again otherwise, from the position
// consumed.  Each record reaches the app as UARecordsMsg, and UAFetchEndMsg
// ends the fetch.  One fetch per stream id is carried at a time.
func (c *X2cli) Fetch(id x2.RequestId, sid x2.StreamId, beg, end uint64, flags x2.FetchFlags) *Refusal {
	defer c.tidy()
	if !c.runningQ() {
		return refuse(x2.Refusal_why_not_running, 0)
	}
	if r := c.appIdRefusal(id); r != nil {
		return r
	}
	if c.fetchAt[sid] != nil {
		return refuse(x2.Refusal_why_in_use, 0)
	}
	s := c.heldStream(sid)
	if s == nil {
		return refuse(x2.Refusal_why_unknown, 0)
	}
	f := &fetch{id: id, key: sid, consumed: beg, end: end, flags: flags}
	c.fetches = append(c.fetches, f)
	c.fetchBy[f.id] = f
	c.fetchAt[f.key] = f
	if s.gwOpen {
		c.sendFetch(f)
	}
	return nil
}

// sendFetch sends fetch F from its position consumed, on its stream id.
func (c *X2cli) sendFetch(f *fetch) {
	f.out = true
	var msg x2.UGFetchMsg
	msg.Init()
	msg.RequestId = f.id
	msg.StreamId = f.key
	msg.BegSeq = f.consumed
	msg.EndSeq = f.end
	msg.Flags = f.flags
	c.send(&msg)
}

// FetchAbort ends the app's fetch ID, with TEXT as the reason the gateway
// echoes (lib_x2cli's FetchAbort).  A fetch out ends with the gateway's end,
// which the abort asks for (UGEndRequestMsg).  A fetch not out ends at once
// with UAFetchEndMsg retcode 1 and the abort's text.  An id the x2cli library
// carries no fetch under goes to the gateway as it is, which ends a watch or a
// subscription the app sent itself; that needs a logged-in connection.  A
// second abort while one is out, and an abort naming an open's id, which would
// end the open early, are in use.
func (c *X2cli) FetchAbort(id x2.RequestId, text []byte) *Refusal {
	defer c.tidy()
	if !c.runningQ() {
		return refuse(x2.Refusal_why_not_running, 0)
	}
	f := c.fetchFind(id)
	switch {
	case !appIdOkQ(id):
		return refuse(x2.Refusal_why_reserved, 0)
	case f != nil && f.abort, f == nil && c.idHeldQ(id):
		return refuse(x2.Refusal_why_in_use, 0)
	case f != nil && f.out:
		f.abort = true
		f.text = append([]byte(nil), text...)
		c.send(&x2.UGEndRequestMsg{RequestId: f.id, Text: text})
	case f != nil:
		c.dropFetch(f)
		c.tell(&x2.UAFetchEndMsg{RequestId: f.id, Retcode: 1, Text: append([]byte(nil), text...)})
	case !c.loggedInQ():
		return refuse(x2.Refusal_why_not_open, 0)
	default:
		c.send(&x2.UGEndRequestMsg{RequestId: id, Text: text})
	}
	return nil
}

// reservedTypes are the gateway messages the x2cli library sends itself, which
// a Send may not carry.
var reservedTypes = map[uint32]bool{
	x2.UGConnectMsg_Type:     true,
	x2.UGAuthMsg_Type:        true,
	x2.HbMsg_Type:            true,
	x2.UGOpenStreamMsg_Type:  true,
	x2.UGCloseStreamMsg_Type: true,
	x2.UGPubMsg_Type:         true,
	x2.Seqmsg_Type:           true,
	x2.UGSyncMsg_Type:        true,
	x2.UGPubcreditMsg_Type:   true,
	x2.UGFetchMsg_Type:       true,
	x2.UGEndRequestMsg_Type:  true,
}

// Send sends FRAME, one whole x2 message, as it is, on a logged-in connection
// (lib_x2cli's out_WriteReserve of a raw message): a query, a command, a watch,
// the watch rate, in-order delivery.  The gateway's answers reach the app as
// UAGwMsg and UAGwErrorMsg.  A frame that does not hold one whole message names
// nothing (why 3), and a message the x2cli library sends itself is reserved
// (why 6).  The x2cli library sends nothing of a Send again after a lost
// connection, so the app states what belongs to the session on every
// UAAuthOkMsg.
func (c *X2cli) Send(frame []byte) *Refusal {
	defer c.tidy()
	if !c.runningQ() {
		return refuse(x2.Refusal_why_not_running, 0)
	}
	switch {
	case reservedTypes[cliType(frame)]:
		return refuse(x2.Refusal_why_reserved, 0)
	case len(frame) < 8 || int(binary.LittleEndian.Uint32(frame[4:])) != len(frame):
		return refuse(x2.Refusal_why_unknown, 0)
	case !c.loggedInQ():
		return refuse(x2.Refusal_why_not_open, 0)
	}
	c.sendRaw(frame)
	return nil
}

// ReadPause holds the gateway's input while PAUSED, and releases it after
// (lib_x2cli's ReadPause).  The loop stops reading the connection while it
// stands, and the x2cli library stops counting silence.  It is taken before
// Start, and refused why 1 after UAEndedMsg.
func (c *X2cli) ReadPause(paused bool) *Refusal {
	defer c.tidy()
	if c.phase == phEnded {
		return refuse(x2.Refusal_why_not_running, 0)
	}
	c.paused = paused
	return nil
}

// Leave ends the x2cli library on purpose (lib_x2cli's Leave): the connection
// is hung up, the app hears UADisconnectedMsg when one was up, and then
// UAEndedMsg with reason Success.  Before Start and after UAEndedMsg it is
// refused why 1.
func (c *X2cli) Leave() *Refusal {
	defer c.tidy()
	if !c.runningQ() {
		return refuse(x2.Refusal_why_not_running, 0)
	}
	c.end(x2.Reason_Success)
	return nil
}
