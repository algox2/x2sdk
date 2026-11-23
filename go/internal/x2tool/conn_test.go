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
// Source: go/internal/x2tool/conn_test.go
//

package x2tool

import (
	"errors"
	"io"
	"net"
	"os"
	"path/filepath"
	"strconv"
	"strings"
	"sync/atomic"
	"syscall"
	"testing"
	"time"

	x2gen "algox2/go/gen/x2"
	"algox2/go/x2"
)

// listen returns a listener on a free local port, which closes when the test
// ends, and the connections it accepts.
func listen(t *testing.T) (net.Listener, chan net.Conn) {
	t.Helper()
	ln, err := net.Listen("tcp", ":0")
	if err != nil {
		t.Fatal(err)
	}
	t.Cleanup(func() { ln.Close() })
	acc := make(chan net.Conn, 4)
	go func() {
		for {
			c, err := ln.Accept()
			if err != nil {
				return
			}
			acc <- c
		}
	}()
	return ln, acc
}

// lines returns what OUT holds, and empties it.
func lines(out *strings.Builder) string {
	ret := out.String()
	out.Reset()
	return ret
}

// Hand a connection log the events of a run against a gateway at a host:port
// with an empty host, as a local instance names one, and check that every
// line matches lib_x2cli's:
// 1. Hand it the first AuthOk, and check that no line prints.
// 2. Hand it a second AuthOk, and check the connected line.
// 3. Hand it the Disconnected of a connection the gateway closed, and of one
// the client hung up, and check each disconnected line with an empty err.
// 4. Hand it the Disconnected of a connection reset, and check the errno's
// text as strerror spells it.
// 5. End the run as a client whose last dial was refused, and check the
// connect_error line.
// 6. Mark the tool's leave, hand it a Disconnected, and end the run with a
// lost connection as the last failure, and check that nothing prints, and that
// the log counted two logins and the three connections lost before the leave.
// 7. Hand the same events to the log of a native-api userproc, and check that
// nothing prints.
// 8. End a run with a refused login, and with the app's own error, and check
// that End returns each error as it came, for the tool to print.
func TestConnLines(t *testing.T) {
	addr := ":8850"
	refused := &net.OpError{Op: "dial", Err: os.NewSyscallError("connect", syscall.ECONNREFUSED)}
	reset := &net.OpError{Op: "read", Err: os.NewSyscallError("read", syscall.ECONNRESET)}
	unreachable := &x2.EndError{Reason: x2gen.Reason_Gateway_unreachable, Last: refused, Addr: addr, Dial: true}
	var out strings.Builder
	l := &Log{tool: "x2read", out: &out}
	l.event(x2.AuthOk{Addr: addr})
	if got := lines(&out); got != "" {
		t.Errorf("first login printed %q", got)
	}
	l.event(x2.AuthOk{Addr: addr})
	if got, want := lines(&out), "x2read.connected  gw:0.0.0.0:8850  path:\"\"\n"; got != want {
		t.Errorf("second login printed %q, want %q", got, want)
	}
	for _, err := range []error{io.EOF, nil} {
		l.event(x2.Disconnected{Addr: addr, Err: err})
		if got, want := lines(&out), "x2read.disconnected  gw:0.0.0.0:8850  err:\"\"\n"; got != want {
			t.Errorf("connection lost with %v printed %q, want %q", err, got, want)
		}
	}
	l.event(x2.Disconnected{Addr: addr, Err: reset})
	if got, want := lines(&out), "x2read.disconnected  gw:0.0.0.0:8850  err:\"Connection reset by peer\"\n"; got != want {
		t.Errorf("reset connection printed %q, want %q", got, want)
	}
	l.End(unreachable)
	if got, want := lines(&out), "x2read.connect_error  gw:0.0.0.0:8850  path:\"\"  err:\"Connection refused\"\n"; got != want {
		t.Errorf("end printed %q, want %q", got, want)
	}
	l.leaving = true
	l.event(x2.Disconnected{Addr: addr})
	l.End(&x2.EndError{Reason: x2gen.Reason_Gateway_unreachable, Addr: addr})
	if got := lines(&out); got != "" {
		t.Errorf("the tool's leave printed %q", got)
	}
	if l.Logins() != 2 || l.Drops() != 3 {
		t.Errorf("the log counted %d logins and %d lost connections, want 2 and 3", l.Logins(), l.Drops())
	}
	shm := &Log{tool: "x2read", shm: true, out: &out}
	for _, ev := range []x2.Event{x2.AuthOk{}, x2.AuthOk{}, x2.Disconnected{Err: reset}} {
		shm.event(ev)
	}
	shm.End(unreachable)
	if got := lines(&out); got != "" {
		t.Errorf("a userproc printed %q", got)
	}
	unauthorized := &x2.EndError{Reason: x2gen.Reason_Unauthorized}
	own := errors.New("the app's error")
	for _, err := range []error{unauthorized, own} {
		if got := l.End(err); got != err {
			t.Errorf("End(%v) returned %v", err, got)
		}
	}
}

// Hand a quiet connection log the events of a run, and check that only the
// connect_error line prints:
// 1. Hand it two AuthOk and a Disconnected, and check that nothing prints.
// 2. End the run as a client whose last dial was of a socket file that does
// not exist, and check the connect_error line, which names the socket file.
func TestConnLinesQuiet(t *testing.T) {
	sock := filepath.Join(t.TempDir(), "gw.sock")
	var out strings.Builder
	l := &Log{tool: "x2write", quiet: true, out: &out}
	for _, ev := range []x2.Event{x2.AuthOk{Addr: sock}, x2.AuthOk{Addr: sock}, x2.Disconnected{Addr: sock, Err: io.EOF}} {
		l.event(ev)
	}
	if got := lines(&out); got != "" {
		t.Errorf("quiet run printed %q", got)
	}
	missing := &net.OpError{Op: "dial", Err: os.NewSyscallError("connect", syscall.ENOENT)}
	l.End(&x2.EndError{Reason: x2gen.Reason_Gateway_unreachable, Last: missing, Addr: sock, Dial: true})
	if got, want := lines(&out), "x2write.connect_error  gw:0.0.0.0:0  path:"+sock+"  err:\"No such file or directory\"\n"; got != want {
		t.Errorf("end printed %q, want %q", got, want)
	}
}

// Run a quiet tool's client against a port that refuses every dial, with no
// retry, and check that it ends with the connect_error line of that dial and
// nothing more to print.
func TestRunConnectError(t *testing.T) {
	ln, _ := listen(t)
	port := ln.Addr().(*net.TCPAddr).Port
	ln.Close()
	cmd, err := Parse([]string{"-gw::" + strconv.Itoa(port), "-conn_max_retry:0", "-q", "-token:tok"}, []string{"gw", "conn_max_retry", "q", "token"})
	if err != nil {
		t.Fatal(err)
	}
	opts, log, err := Options(cmd, "x2read", "random")
	if err != nil {
		t.Fatal(err)
	}
	var out strings.Builder
	log.out = &out
	err = x2.Run(opts, log.Watch(func(*x2.Client, x2.Event) {}))
	if got := log.End(err); got != ErrPrinted {
		t.Errorf("the run ended with %v, want nothing more to print", got)
	}
	want := "x2read.connect_error  gw:0.0.0.0:" + strconv.Itoa(port) + "  path:\"\"  err:\"Connection refused\"\n"
	if got := out.String(); got != want {
		t.Errorf("the run printed %q, want %q", got, want)
	}
}

// Read the dial options from command lines, and check that -conn_max_retry,
// -conn_backoff and -conn_timeout reach the loop's options, with the C++ tools'
// defaults when the command line leaves them out, and that a value off their
// type is refused.
func TestOptions(t *testing.T) {
	t.Setenv("X2TOKEN", "tok")
	cases := []struct {
		args     []string
		maxRetry uint32
		backoff  time.Duration
		timeout  time.Duration
	}{
		{[]string{"-gw:127.0.0.1:1"}, 6, 10 * time.Second, 10 * time.Second},
		{[]string{"-gw:127.0.0.1:1", "-conn_max_retry:0", "-conn_backoff:0", "-conn_timeout:0"}, 0, 0, 0},
		{[]string{"-gw:127.0.0.1:1", "-conn_max_retry:3", "-conn_backoff:0.25", "-conn_timeout:2.5"}, 3, 250 * time.Millisecond, 2500 * time.Millisecond},
	}
	known := []string{"gw", "conn_max_retry", "conn_backoff", "conn_timeout"}
	for _, c := range cases {
		cmd, err := Parse(c.args, known)
		if err != nil {
			t.Fatal(err)
		}
		opts, _, err := Options(cmd, "x2read", "lb")
		if err != nil {
			t.Fatalf("%v: %v", c.args, err)
		}
		if opts.ConnMaxRetry != c.maxRetry || opts.ConnBackoff != c.backoff || opts.ConnTimeout != c.timeout {
			t.Errorf("%v: ConnMaxRetry %v ConnBackoff %v ConnTimeout %v, want %d, %v and %v", c.args, opts.ConnMaxRetry, opts.ConnBackoff, opts.ConnTimeout, c.maxRetry, c.backoff, c.timeout)
		}
		if strings.Join(opts.Gw, ",") != "127.0.0.1:1" || opts.Token != "tok" || !opts.Heartbeat {
			t.Errorf("%v: Gw %q Token %q Heartbeat %v", c.args, opts.Gw, opts.Token, opts.Heartbeat)
		}
	}
	for _, arg := range []string{"-conn_max_retry:-1", "-conn_max_retry:4294967296", "-conn_backoff:x", "-conn_backoff:NaN", "-conn_backoff:1e10", "-conn_timeout:x", "-conn_timeout:Inf"} {
		cmd, err := Parse([]string{"-gw:127.0.0.1:1", arg}, known)
		if err != nil {
			t.Fatal(err)
		}
		if _, _, err := Options(cmd, "x2read", "lb"); err == nil {
			t.Errorf("Options took %s", arg)
		}
	}
}

// Run a tool's client against a gateway that closes every connection before
// the login, and check that the client spends its retry budget as lib_x2cli
// spends it before the first login:
// 1. Run with -conn_max_retry:2 and -conn_backoff:0.05.
// 2. Check that Run ends with the reason Gateway_unreachable, and that the
// gateway took three connections, one per pass.
// 3. Check that the client waited out the backoff between two dials, and that
// the tool has nothing to print of the end, as the C++ tool prints nothing.
func TestRunSpendsRetryBudget(t *testing.T) {
	ln, acc := listen(t)
	var naccept atomic.Int32
	go func() {
		for c := range acc {
			naccept.Add(1)
			c.Close()
		}
	}()
	cmd, err := Parse([]string{"-gw:" + ln.Addr().String(), "-conn_max_retry:2", "-conn_backoff:0.05", "-q", "-token:tok"}, []string{"gw", "conn_max_retry", "conn_backoff", "q", "token"})
	if err != nil {
		t.Fatal(err)
	}
	opts, log, err := Options(cmd, "x2read", "random")
	if err != nil {
		t.Fatal(err)
	}
	start := time.Now()
	err = x2.Run(opts, log.Watch(func(*x2.Client, x2.Event) {}))
	if got := log.End(err); got != ErrPrinted {
		t.Errorf("the tool ends with %v, want nothing more to print", got)
	}
	var end *x2.EndError
	if !errors.As(err, &end) || end.Reason != x2gen.Reason_Gateway_unreachable {
		t.Fatalf("Run ended with %v, want the gateway unreachable", err)
	}
	if took := time.Since(start); took < 100*time.Millisecond {
		t.Errorf("three dials took %v, under two backoffs", took)
	}
	// a connection that the client dialed waits in the listener's queue until
	// the accept takes it
	deadline := time.Now().Add(5 * time.Second)
	for naccept.Load() < 3 && time.Now().Before(deadline) {
		time.Sleep(10 * time.Millisecond)
	}
	time.Sleep(100 * time.Millisecond)
	if got := naccept.Load(); got != 3 {
		t.Errorf("the client dialed %d times, want 3", got)
	}
}
