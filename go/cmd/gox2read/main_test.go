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
// Source: go/cmd/gox2read/main_test.go
//

package main

import (
	"bytes"
	"os"
	"reflect"
	"sort"
	"strconv"
	"strings"
	"sync"
	"syscall"
	"testing"
	"time"

	"algox2/go/internal/fakegw"
	"algox2/go/x2"
)

// Read positionals of each kind on the command line, and check what the tool
// reads or refuses for each:
// 1. Read a stream without a range, one with a range, and one with a range and
// a path holding a dot, and check the stream and the read that each resolves
// to for an open that answered start 3 and eof 30.
// 2. Check that a malformed key part is refused with "bad key address", and a
// well-formed one with the pointer to the C++ x2read.
// 3. Check that a range off the grammar, a byte after a number included, is
// refused with "bad range".
func TestStreamAddress(t *testing.T) {
	reads := []struct {
		text     string
		name     string
		beg, end uint64
	}{
		{"/t/p", "/t/p", 3, x2.Tail},
		{"/t/p@1..eof", "/t/p", 1, 30},
		{"/t/p.q@-5..", "/t/p.q", 25, x2.Tail},
	}
	for _, c := range reads {
		r, _, err := newReader([]string{"-gw:127.0.0.1:1", c.text})
		if err != nil {
			t.Fatalf("%s: %v", c.text, err)
		}
		sp := r.specs[0]
		if beg, end := sp.resolve(3, 30); sp.name != c.name || beg != c.beg || end != c.end {
			t.Errorf("%s reads %s [%d, %d), want %s [%d, %d)", c.text, sp.name, beg, end, c.name, c.beg, c.end)
		}
	}
	refusals := []struct{ text, want string }{
		{"/public/kv[a", "bad key address /public/kv[a"},
		{"/fraud/tx:card", "bad key address /fraud/tx:card"},
		{"/public/kv[a]", "key address /public/kv[a]: read it with the C++ x2read"},
		{"/sys/cmd[x2db.%]@..", "key address /sys/cmd[x2db.%]@..: read it with the C++ x2read"},
		{"/t/p@x..y", "bad range x..y"},
		{"/t/p@1x", "bad range 1x"},
	}
	for _, c := range refusals {
		if _, _, err := newReader([]string{"-gw:127.0.0.1:1", c.text}); err == nil || err.Error() != c.want {
			t.Errorf("%s is refused with %v, want %q", c.text, err, c.want)
		}
	}
}

// syncBuf is the tool's stdout in a test: the loop's goroutine writes it, and
// the test reads it.
type syncBuf struct {
	mu sync.Mutex
	b  bytes.Buffer
}

func (s *syncBuf) Write(p []byte) (int, error) {
	s.mu.Lock()
	defer s.mu.Unlock()
	return s.b.Write(p)
}

// reports returns the report.x2read lines that S holds, each as its fields in
// order, a field being its name and its value.
func (s *syncBuf) reports() [][][2]string {
	s.mu.Lock()
	text := s.b.String()
	s.mu.Unlock()
	var ret [][][2]string
	for _, line := range strings.Split(text, "\n") {
		parts := strings.Split(line, "  ")
		if parts[0] != "report.x2read" {
			continue
		}
		var fields [][2]string
		for _, p := range parts[1:] {
			k, v, _ := strings.Cut(p, ":")
			fields = append(fields, [2]string{k, v})
		}
		ret = append(ret, fields)
	}
	return ret
}

// field returns the value of field NAME of the report REP.
func field(rep [][2]string, name string) string {
	for _, f := range rep {
		if f[0] == name {
			return f[1]
		}
	}
	return ""
}

// Read with -progress across a cut connection, and check that the reports
// print at the interval with the C++ x2read's fields, and that the final one
// counts the whole run:
// 1. Put records a to c on /t/p, and read /t/p@..5 with -progress:0.05, so the
// read waits past the eof for two more.
// 2. Wait for two progress reports with tot_msgs:3, and check that the second
// one's msg_sec is 0, since no message came in its interval.
// 3. Put d and e, and cut the connection.  The client logs in again and
// fetches on from position 3, and the read ends at 5.
// 4. Check that every report carries the C++ fields in their order, names the
// read, and that elapsed never falls.
// 5. Check that the final report counts 5 messages, two logins and one lost
// connection, and that its msg_sec runs over the whole run.
func TestProgress(t *testing.T) {
	gw := fakegw.New(t)
	gw.Put("/t/p", "a", "b", "c")
	r, opts, err := newReader([]string{"-gw:127.0.0.1:1", "-q", "-format:none", "-conn_backoff:0", "-progress:0.05", "-token:t", "/t/p@..5"})
	if err != nil {
		t.Fatal(err)
	}
	opts.Dialer = gw.Dialer
	out := &syncBuf{}
	done := make(chan error, 1)
	go func() {
		done <- r.run(opts, out)
	}()
	deadline := time.Now().Add(5 * time.Second)
	var at3 [][][2]string
	for len(at3) < 2 && time.Now().Before(deadline) {
		time.Sleep(10 * time.Millisecond)
		at3 = at3[:0]
		for _, rep := range out.reports() {
			if field(rep, "tot_msgs") == "3" {
				at3 = append(at3, rep)
			}
		}
	}
	if len(at3) < 2 {
		t.Fatalf("no two progress reports at tot_msgs:3: %q", out.reports())
	}
	if got := field(at3[1], "msg_sec"); got != "0" {
		t.Errorf("a report after an interval with no message has msg_sec:%s", got)
	}
	gw.Put("/t/p", "d", "e")
	gw.Cut()
	select {
	case err := <-done:
		if err != nil {
			t.Fatalf("the read failed: %v", err)
		}
	case <-time.After(5 * time.Second):
		t.Fatal("the read did not end")
	}
	reps := out.reports()
	order := []string{"id", "stream", "gw", "msg_sec", "mb_sec", "tot_bytes", "tot_msgs", "elapsed", "time", "n_connect", "n_disconnect"}
	prev := 0.0
	for _, rep := range reps {
		var names []string
		for _, f := range rep {
			names = append(names, f[0])
		}
		if !reflect.DeepEqual(names, order) {
			t.Fatalf("a report has the fields %q, want %q", names, order)
		}
		if field(rep, "id") != "x2write-0-0" || field(rep, "stream") != "/t/p@..5" || field(rep, "gw") != "127.0.0.1:1" {
			t.Errorf("a report names id %s stream %s gw %s", field(rep, "id"), field(rep, "stream"), field(rep, "gw"))
		}
		elapsed, _ := strconv.ParseFloat(field(rep, "elapsed"), 64)
		if elapsed < prev {
			t.Errorf("elapsed fell from %v to %v", prev, elapsed)
		}
		prev = elapsed
	}
	final := reps[len(reps)-1]
	if field(final, "tot_msgs") != "5" || field(final, "n_connect") != "2" || field(final, "n_disconnect") != "1" {
		t.Errorf("the final report is %q", final)
	}
	rate, _ := strconv.ParseFloat(field(final, "msg_sec"), 64)
	if got := rate * prev; got < 4.99 || got > 5.01 {
		t.Errorf("the final msg_sec %v over elapsed %v counts %v messages, want 5", rate, prev, got)
	}
}

// runReader starts the read that ARGS ask for against GW on a goroutine, and
// returns its stdout and the channel that its run's error comes on.
func runReader(t *testing.T, gw *fakegw.Gw, args ...string) (*syncBuf, chan error) {
	t.Helper()
	r, opts, err := newReader(append([]string{"-gw:127.0.0.1:1", "-conn_backoff:0", "-token:t"}, args...))
	if err != nil {
		t.Fatal(err)
	}
	opts.Dialer = gw.Dialer
	out := &syncBuf{}
	done := make(chan error, 1)
	go func() {
		done <- r.run(opts, out)
	}()
	return out, done
}

// waitRun returns the error of the run that DONE reports, and fails the test
// when the run has not ended within 5 seconds.
func waitRun(t *testing.T, done chan error) error {
	t.Helper()
	select {
	case err := <-done:
		return err
	case <-time.After(5 * time.Second):
		t.Fatal("the read did not end")
	}
	return nil
}

// Read two streams in one run across a cut connection, and check that each read
// resumes from its own position and that the run ends once both ranges are read:
// 1. Put a to f on /t/a and g to j on /t/b, and have the gateway cut the
// connection after it delivered two messages.
// 2. Read /t/a@..6 and /t/b@1..eof with -report.
// 3. Check that the run ends with no error, and that it printed a to f and h to
// j once each.
// 4. Check that the report counts the 9 messages and two logins, and names both
// streams as the command line does.
func TestSeveralStreams(t *testing.T) {
	gw := fakegw.New(t)
	gw.Put("/t/a", "a", "b", "c", "d", "e", "f")
	gw.Put("/t/b", "g", "h", "i", "j")
	gw.CutAfter = 2
	out, done := runReader(t, gw, "-q", "-report", "/t/a@..6", "/t/b@1..eof")
	if err := waitRun(t, done); err != nil {
		t.Fatalf("the read failed: %v", err)
	}
	var data []string
	out.mu.Lock()
	for _, line := range strings.Split(strings.TrimSuffix(out.b.String(), "\n"), "\n") {
		if !strings.HasPrefix(line, "report.x2read") {
			data = append(data, line)
		}
	}
	out.mu.Unlock()
	sort.Strings(data)
	if got := strings.Join(data, " "); got != "a b c d e f h i j" {
		t.Errorf("the read printed %q", got)
	}
	reps := out.reports()
	if len(reps) != 1 {
		t.Fatalf("the read printed %d reports", len(reps))
	}
	if field(reps[0], "tot_msgs") != "9" || field(reps[0], "n_connect") != "2" || field(reps[0], "stream") != "/t/a@..6,/t/b@1..eof" {
		t.Errorf("the report is %q", reps[0])
	}
}

// Send SIGTERM to a read that follows the tail, and check that the run ends
// with no error and prints the final report, as the C++ x2read does:
// 1. Put a to c on /t/s, and read /t/s with -progress:0.05 and -format:none.
// 2. Wait for a progress report with tot_msgs:3, and send this process SIGTERM.
// 3. Check that the run ends with no error, and that its last report counts the
// 3 messages.
func TestSigterm(t *testing.T) {
	gw := fakegw.New(t)
	gw.Put("/t/s", "a", "b", "c")
	out, done := runReader(t, gw, "-format:none", "-progress:0.05", "/t/s")
	deadline := time.Now().Add(5 * time.Second)
	at3 := func() bool {
		for _, rep := range out.reports() {
			if field(rep, "tot_msgs") == "3" {
				return true
			}
		}
		return false
	}
	for !at3() && time.Now().Before(deadline) {
		time.Sleep(10 * time.Millisecond)
	}
	if !at3() {
		t.Fatalf("no progress report at tot_msgs:3: %q", out.reports())
	}
	if err := syscall.Kill(os.Getpid(), syscall.SIGTERM); err != nil {
		t.Fatal(err)
	}
	if err := waitRun(t, done); err != nil {
		t.Fatalf("the read failed: %v", err)
	}
	reps := out.reports()
	if got := field(reps[len(reps)-1], "tot_msgs"); got != "3" {
		t.Errorf("the final report counts %s messages", got)
	}
}
