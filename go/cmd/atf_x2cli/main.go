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
// Source: go/cmd/atf_x2cli/main.go
//

// Command atf_x2cli is the Go client's driver for the conformance comptests.
// It runs the loop of package x2 against the gateway -gw names, runs one app
// request per line of stdin, and prints each event as one line on stdout, in
// the words and the format of the C++ atf_x2cli (cpp/atf_x2cli), so one
// comptest drives either.
//
//	atf_x2cli -gw:<host:port> [-token:TOKEN] [-cwd:DIR]
//
// The requests name streams as the opens named them, a name without a leading
// slash under -cwd, and the events print them the same way.  Ids are the
// app's request ids, which the test picks:
//
//	open <id> <mode> <stream> [<replica>]  open STREAM in MODE (read, lane, append, held, standby)
//	end <id>                               end the open request ID
//	fetch <id> <stream> <beg> [<end>]      read STREAM from BEG to END, or follow its tail
//	abort <id>                             abort the fetch ID
//	pub <stream> <text>...                 publish each TEXT as one record, at the next seqnos
//	fill <stream> <n> <bytes>              publish N records of BYTES bytes each, at the next seqnos
//	replay <stream> <from>                 publish again every record from seqno FROM on
//	seek <stream> <seq>                    publish the next record at seqno SEQ
//	puback <id> <stream> <text>            publish TEXT with an ack under request ID
//	sync <stream>                          ask where STREAM ends
//	close <stream>                         close STREAM
//	cmd <id> <text>...                     send TEXT as an x2 command under request ID, as it is
//	pubtype <stream> <type> <text>         publish one message of the app's type number TYPE, body TEXT
//	appmsg <file>                          register the openacr layout FILE holds
//
// The end of stdin ends the process.  A reason prints as its number.  The
// x2cli library refuses some requests that lib_x2cli carries out; a refusal
// prints refused.  A pubcredit refusal is the app's to wait out, so the driver
// publishes again from the refused record once PubRoom comes, and holds
// stdin meanwhile, as an app whose publish blocks.  lib_x2cli sends the same
// requests in the same order behind the records.
//
// The loop takes the stdin lines and the events in the order they arrive, and
// each of the driver's handlers stands for a hook of the C++ driver.
package main

import (
	"encoding/binary"
	"fmt"
	"os"
	"strconv"
	"strings"
	"time"

	"algox2/go/algo_lib"
	"algox2/go/gen/ams"
	x2gen "algox2/go/gen/x2"
	"algox2/go/internal/x2tool"
	"algox2/go/lib_x2prot"
	"algox2/go/x2"
	"algox2/go/x2/x2cli"
)

// stream is a stream an open answered: its name, its id, the producer's next
// seqno after a write open, and the text of each record published, by seqno.
type stream struct {
	name    string
	sid     x2gen.StreamId
	write   bool
	nextSeq uint64
	source  []string
	// the seqno a pubcredit refusal stopped at, and whether it waits for
	// PubRoom
	roomSeq  uint64
	roomWait bool
}

// driver is the state of the driver: the streams the opens named, the stream
// of each fetch, and the stdin input.  The loop's handlers alone touch it.
type driver struct {
	cwd    string
	in     *x2.Input
	byName map[string]*stream
	bySid  map[x2gen.StreamId]*stream
	fetch  map[x2gen.RequestId]*stream
	procId ams.ProcId
	done   bool // stdin ended, which ends the printing
	ended  bool // the x2cli library ended on its own
	// the stream whose gateway close the last event printed: the gateway
	// closes a stream once, and the x2cli library ends the write role of each
	// write open of it with one WriteEnd after another
	shut    x2gen.StreamId
	shutSet bool
}

func main() {
	x2tool.LimitProcs()
	err := run()
	if err != nil {
		fmt.Fprintln(os.Stderr, "atf_x2cli.error", strconv.Quote(err.Error()))
	}
	if err != nil {
		os.Exit(1)
	}
}

// run reads the command line and runs the loop until stdin ends, or until the
// x2cli library ends on its own, as lib_x2cli's does when its passes over -gw
// run out.  That end prints atf_x2cli.ended, and the process exits 1.
func run() error {
	cmd, err := x2tool.Parse(x2.Args(), []string{"gw", "token", "cwd", "in"})
	if err != nil {
		return err
	}
	gw, err := x2tool.ResolveGw(cmd.Str("gw", ""), "")
	if err != nil {
		return err
	}
	d := &driver{
		cwd:    cmd.Str("cwd", ""),
		byName: map[string]*stream{},
		bySid:  map[x2gen.StreamId]*stream{},
		fetch:  map[x2gen.RequestId]*stream{},
	}
	d.procId.Init()
	d.procId.SetProctype(ams.Proctype_x2cli)
	d.in = x2.Lines(os.Stdin, d.request, d.end)
	err = x2.Run(x2.Options{
		Gw:    gw,
		Token: cmd.Str("token", ""),
		// a test may wait longer than the gateway's idle drop between two
		// requests, so the client beats as an app's does
		Heartbeat:    true,
		Pubcredit:    true,
		ConnMaxRetry: 6,
		ConnTimeout:  10 * time.Second,
		ProcId:       d.procId,
	}, d.event, d.in)
	if d.ended {
		os.Exit(1)
	}
	return err
}

// print writes one event line: the event's name and its fields.  The printing
// ends with stdin.
func (d *driver) print(event string, fields ...string) {
	if d.done {
		return
	}
	os.Stdout.WriteString("atf_x2cli." + event + strings.Join(fields, "") + "\n")
}

// id returns the request id of the test's value VALUE.
func (d *driver) id(value uint64) x2gen.RequestId {
	return x2gen.RequestId{ProcId: d.procId, Value: value}
}

// appValue returns the test's value of request id ID, or 0 for an id the test
// did not pick: the gateway's, or the x2cli library's own.
func (d *driver) appValue(id x2gen.RequestId) uint64 {
	if id.ProcId == d.procId && id.Value < x2cli.CliIdBase {
		return id.Value
	}
	return 0
}

// fullName returns the full name of NAME: a name without a leading slash is
// under -cwd.
func (d *driver) fullName(name string) string {
	if d.cwd != "" && !strings.HasPrefix(name, "/") {
		return d.cwd + "/" + name
	}
	return name
}

// shownName returns NAME as the events print it: under -cwd, without the
// directory.
func (d *driver) shownName(name string) string {
	if d.cwd != "" && strings.HasPrefix(name, d.cwd+"/") {
		return name[len(d.cwd)+1:]
	}
	return name
}

// sidName returns the name an event prints for stream SID.
func (d *driver) sidName(sid x2gen.StreamId) string {
	if st := d.bySid[sid]; st != nil {
		return d.shownName(st.name)
	}
	return strconv.FormatUint(sid.Value, 10)
}

// refuse prints that request VERB on stream NAME was not carried out.
func (d *driver) refuse(verb, name string) {
	d.print("refused", algo_lib.Keyval("verb", verb), algo_lib.Keyval("name", name))
}

// num returns the number in WORD, or 0.
func num(word string) uint64 {
	n, _ := strconv.ParseUint(word, 10, 64)
	return n
}

// fillText returns the text of record SEQ of a fill: SIZE bytes of one
// letter, which the seqno picks.
func fillText(seq, size uint64) string {
	return strings.Repeat(string(rune('a'+seq%26)), int(size))
}

// end takes the end of stdin: the requests are done, and so is the process.
func (d *driver) end(c *x2.Client, err error) {
	d.done = true
	c.Leave()
}

// waiting reports whether a stream waits for PubRoom after a pubcredit
// refusal.
func (d *driver) waiting() bool {
	for _, st := range d.bySid {
		if st.roomWait {
			return true
		}
	}
	return false
}

// publish keeps TEXT as the record at ST's next seqno, and sends it for the
// request VERB.
func (d *driver) publish(c *x2.Client, st *stream, text, verb string) {
	for uint64(len(st.source)) <= st.nextSeq {
		st.source = append(st.source, "")
	}
	st.source[st.nextSeq] = text
	d.send(c, st, st.nextSeq, verb)
}

// send publishes the record ST's source holds at seqno SEQ, for the request
// VERB, and moves the stream's cursor past it.  A pubcredit refusal keeps the
// seqno, and holds stdin until PubRoom publishes again from there; any
// other refusal prints.
func (d *driver) send(c *x2.Client, st *stream, seq uint64, verb string) {
	st.nextSeq = seq + 1
	if st.roomWait {
		return
	}
	if r := c.Publish(st.sid, seq, x2.RawRecord([]byte(st.source[seq]))); r != nil {
		if r.Why == x2gen.Refusal_why_no_room {
			st.roomSeq = seq
			st.roomWait = true
			d.in.Hold(true)
		} else {
			d.refuse(verb, d.shownName(st.name))
		}
	}
}

// request runs the request LINE.
func (d *driver) request(c *x2.Client, raw []byte) {
	line := strings.TrimSpace(string(raw))
	w := strings.Fields(line)
	verb := ""
	if len(w) > 0 {
		verb = w[0]
	}
	arg := func(i int) string {
		if i < len(w) {
			return w[i]
		}
		return ""
	}
	switch verb {
	case "open":
		modes := map[string]uint8{"read": x2gen.Openmode_read, "lane": x2gen.Openmode_lane, "append": x2gen.Openmode_append, "held": x2gen.Openmode_held, "standby": x2gen.Openmode_standby}
		var replica uint8
		if r := arg(4); r != "" {
			replica = r[0]
		}
		if c.Open(d.id(num(arg(1))), modes[arg(2)], replica, d.fullName(arg(3))) != nil {
			d.refuse("open", arg(3))
		}
	case "end":
		if c.CloseOpen(d.id(num(arg(1)))) != nil {
			d.refuse("end", arg(1))
		}
	case "fetch":
		st := d.byName[d.fullName(arg(2))]
		if st == nil {
			d.refuse("fetch", arg(2))
			break
		}
		end := x2.Tail
		if arg(4) != "" {
			end = num(arg(4))
		}
		var flags x2gen.FetchFlags
		flags.SetAcklevel(1)
		id := d.id(num(arg(1)))
		if c.Fetch(id, st.sid, num(arg(3)), end, flags) != nil {
			d.refuse("fetch", d.shownName(st.name))
		} else {
			d.fetch[id] = st
		}
	case "abort":
		if c.FetchAbort(d.id(num(arg(1))), "") != nil {
			d.refuse("abort", arg(1))
		}
	case "pub":
		st := d.byName[d.fullName(arg(1))]
		if st == nil || !st.write {
			d.refuse("pub", arg(1))
			break
		}
		for _, text := range w[2:] {
			d.publish(c, st, text, "pub")
		}
	case "fill":
		st := d.byName[d.fullName(arg(1))]
		if st == nil || !st.write {
			d.refuse("fill", arg(1))
			break
		}
		for i := uint64(0); i < num(arg(2)); i++ {
			d.publish(c, st, fillText(st.nextSeq, num(arg(3))), "fill")
		}
	case "replay":
		st := d.byName[d.fullName(arg(1))]
		if st == nil || !st.write {
			d.refuse("replay", arg(1))
			break
		}
		for seq := num(arg(2)); seq < uint64(len(st.source)); seq++ {
			d.send(c, st, seq, "replay")
		}
	case "seek":
		// the next record goes at seqno SEQ, as a producer that restarts from an
		// older checkpoint numbers its records from there
		st := d.byName[d.fullName(arg(1))]
		if st == nil || !st.write {
			d.refuse("seek", arg(1))
			break
		}
		st.nextSeq = num(arg(2))
	case "puback":
		st := d.byName[d.fullName(arg(2))]
		if st == nil || !st.write || c.PublishAck(d.id(num(arg(1))), st.sid, x2.RawRecord([]byte(strings.Join(w[3:], " ")))) != nil {
			d.refuse("puback", arg(2))
		}
	case "sync":
		st := d.byName[d.fullName(arg(1))]
		if st == nil || c.Sync(st.sid) != nil {
			d.refuse("sync", arg(1))
		}
	case "close":
		st := d.byName[d.fullName(arg(1))]
		if st == nil || c.CloseStream(st.sid) != nil {
			d.refuse("close", arg(1))
		}
	case "cmd":
		msg := x2gen.UGCmdMsg{RequestId: d.id(num(arg(1))), Payload: []byte(strings.Join(w[2:], " "))}
		frame := make([]byte, msg.Size())
		msg.Encode(frame)
		if c.Send(frame) != nil {
			d.refuse("cmd", arg(1))
		}
	case "pubtype":
		// one message of the app's type number, whose body after the header
		// is the text; a replay sends only the records of pub again
		st := d.byName[d.fullName(arg(1))]
		if st == nil || !st.write {
			d.refuse("pubtype", arg(1))
			break
		}
		text := strings.Join(w[min(3, len(w)):], " ")
		rec := make([]byte, 8+len(text))
		binary.LittleEndian.PutUint32(rec[0:], uint32(num(arg(2))))
		binary.LittleEndian.PutUint32(rec[4:], uint32(len(rec)))
		copy(rec[8:], text)
		seq := st.nextSeq
		st.nextSeq = seq + 1
		if c.Publish(st.sid, seq, rec) != nil {
			d.refuse("pubtype", d.shownName(st.name))
		}
	case "appmsg":
		// a file that does not read is no layout, as lib_x2cli reads an
		// empty text, and the refusal names the file without its directory
		text, _ := os.ReadFile(arg(1))
		if c.AppmsgRegister(text) != nil {
			d.refuse("appmsg", arg(1)[strings.LastIndexByte(arg(1), '/')+1:])
		}
	default:
		d.print("badcmd", algo_lib.Keyval("line", line))
	}
}

// event prints the event EV, and keeps what the requests after it need.
func (d *driver) event(c *x2.Client, ev x2.Event) {
	shut, shutSet := d.shut, d.shutSet
	d.shutSet = false
	switch e := ev.(type) {
	case x2.AuthOk:
		d.print("auth")
	case x2.Disconnected:
		d.print("disconnected")
	case x2.Ended:
		// lib_x2cli ends the main loop with exit code 1 when its passes run out
		// or the gateway refuses the login, and the driver prints why
		if !d.done {
			d.print("ended", algo_lib.Keyval("reason", strconv.Itoa(int(e.Reason.Value))))
			d.ended = true
		}
	case x2.Opened:
		name := string(e.Name)
		st := d.byName[name]
		if st == nil {
			st = &stream{name: name, sid: e.StreamId}
			d.byName[name] = st
			d.bySid[e.StreamId] = st
		}
		if e.Write {
			st.write = true
			st.nextSeq = e.Eof
			if st.roomWait {
				st.roomWait = false
				d.in.Hold(d.waiting())
			}
		}
		yn := "N"
		if e.Write {
			yn = "Y"
		}
		d.print("opened", algo_lib.Keyval("request", u(d.appValue(e.RequestId))), algo_lib.Keyval("name", d.shownName(name)),
			algo_lib.Keyval("write", yn), algo_lib.Keyval("eof", u(e.Eof)))
	case x2.OpenEnd:
		d.print("end", algo_lib.Keyval("request", u(d.appValue(e.RequestId))), algo_lib.Keyval("retcode", strconv.Itoa(int(e.Retcode))))
	case x2.FetchEnd:
		d.print("end", algo_lib.Keyval("request", u(d.appValue(e.RequestId))), algo_lib.Keyval("retcode", strconv.Itoa(int(e.Retcode))))
	case x2.Records:
		st := d.fetch[e.RequestId]
		if st == nil {
			break
		}
		// a RawMsg prints its text, and any other message its type
		x2.EachMessage(e, st.sid, func(rec *x2.Rec) bool {
			field := algo_lib.Keyval("data", string(rec.Data))
			if typ := binary.LittleEndian.Uint32(rec.Payload); typ != x2gen.RawMsg_Type {
				field = algo_lib.Keyval("type", strconv.FormatUint(uint64(typ), 10))
			}
			d.print("record", algo_lib.Keyval("name", d.shownName(st.name)), algo_lib.Keyval("seq", u(rec.Seq)), field)
			return true
		})
	case x2.Gap:
		d.print("gap", algo_lib.Keyval("name", d.sidName(e.StreamId)), algo_lib.Keyval("beg", u(e.Beg)), algo_lib.Keyval("end", u(e.End)))
	case x2.SyncEnd:
		// the gateway answers a sync with its eof, and refuses one with an
		// error under the default request id, which names no app request.  A
		// sync that ended with the write role or with the x2cli library had no
		// answer.
		switch e.Why {
		case x2gen.UASyncEndMsg_why_answered:
			d.print("synced", algo_lib.Keyval("name", d.sidName(e.StreamId)), algo_lib.Keyval("eof", u(e.Eof)))
		case x2gen.UASyncEndMsg_why_refused:
			d.print("error", algo_lib.Keyval("request", "0"), algo_lib.Keyval("reason", strconv.Itoa(int(e.Reason.Value))))
		}
	case x2.WriteEnd:
		// a refused write reopen is the gateway's error under the open's id.  A
		// close that ends the write role prints once per stream, and a preempt
		// prints with the Closed that follows.
		switch {
		case e.Why == x2gen.UAWriteEndMsg_why_refused:
			d.print("error", algo_lib.Keyval("request", u(d.appValue(e.RequestId))), algo_lib.Keyval("reason", strconv.Itoa(int(e.Reason.Value))))
		case e.Closereason.Value == x2gen.Closereason_preempted:
		case shutSet && shut == e.StreamId:
			d.shutSet = true
		default:
			d.print("closed", algo_lib.Keyval("name", d.sidName(e.StreamId)), algo_lib.Keyval("reason", strconv.Itoa(int(e.Closereason.Value))))
			d.shut, d.shutSet = e.StreamId, true
		}
	case x2.Closed:
		d.print("closed", algo_lib.Keyval("name", d.sidName(e.StreamId)), algo_lib.Keyval("reason", strconv.Itoa(int(e.Reason.Value))))
	case x2.Acked:
		d.print("ack", algo_lib.Keyval("request", u(d.appValue(e.RequestId))), algo_lib.Keyval("reason", "0"))
	case x2.Rejected:
		// a publish with an ack carries the app's request id; a rejected
		// sequenced publish carries the default one and names the stream and
		// the seqno
		if app := d.appValue(e.RequestId); app != 0 || e.RequestId.ProcId == d.procId {
			d.print("ack", algo_lib.Keyval("request", u(app)), algo_lib.Keyval("reason", strconv.Itoa(int(e.Reason.Value))))
		} else {
			d.print("rejected", algo_lib.Keyval("name", d.sidName(e.StreamId)), algo_lib.Keyval("seq", u(e.Beg)), algo_lib.Keyval("reason", strconv.Itoa(int(e.Reason.Value))))
		}
	case x2.PubRoom:
		if st := d.bySid[e.StreamId]; st != nil && st.roomWait {
			st.roomWait = false
			for seq := st.roomSeq; seq < uint64(len(st.source)) && !st.roomWait; seq++ {
				d.send(c, st, seq, "pub")
			}
			d.in.Hold(d.waiting())
		}
	case x2.GwMsg:
		// a request the x2cli library does not format is answered by messages
		// it passes through: a command's output and its end
		switch binary.LittleEndian.Uint32(e.Msg) {
		case x2gen.GUCmdOutputMsg_Type:
			var out x2gen.GUCmdOutputMsg
			if out.Decode(e.Msg) == nil {
				d.print("cmdout", algo_lib.Keyval("request", u(d.appValue(out.RequestId))), algo_lib.Keyval("logcat", string(out.Logcat)))
			}
		case x2gen.GUEndRequestMsg_Type:
			var end x2gen.GUEndRequestMsg
			if end.Decode(e.Msg) == nil {
				d.print("end", algo_lib.Keyval("request", u(d.appValue(end.RequestId))), algo_lib.Keyval("retcode", strconv.Itoa(int(end.Retcode))))
			}
		}
	case x2.Appmsg:
		d.print("appmsg", algo_lib.Keyval("schema", lib_x2prot.SchemaIdText(e.SchemaId)), algo_lib.Keyval("local_type", u(uint64(e.LocalType))),
			algo_lib.Keyval("cluster_type", u(uint64(e.ClusterType))), algo_lib.Keyval("error", string(e.Error)))
	case x2.GwError:
		d.print("error", algo_lib.Keyval("request", u(d.appValue(e.RequestId))), algo_lib.Keyval("reason", strconv.Itoa(int(e.Reason.Value))))
	}
}

// u returns N in decimal.
func u(n uint64) string {
	return strconv.FormatUint(n, 10)
}
