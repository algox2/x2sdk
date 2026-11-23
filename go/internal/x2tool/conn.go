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
// Source: go/internal/x2tool/conn.go
//

// A tool's connection to its gateways, and the lines it prints about them.
//
// lib_x2cli prints three lines on stderr about a C++ tool's connection, under
// the tool's name, and a test reads them.  The Go tools print the same lines,
// from what the loop of package x2 tells of the transport: the gateway address
// on AuthOk and Disconnected, the error that ended a connection on
// Disconnected, and the last failure in the *x2.EndError that Run returns.

package x2tool

import (
	"context"
	"errors"
	"fmt"
	"io"
	"os"
	"os/signal"
	"strings"
	"syscall"
	"time"

	"algox2/go/algo_lib"
	x2gen "algox2/go/gen/x2"
	"algox2/go/x2"
)

// Log prints what lib_x2cli prints of a C++ tool's connection, on stderr and
// under the tool's name:
//
//	<tool>.connected  gw:<gw>  path:<path>                a login after the first one
//	<tool>.disconnected  gw:<gw>  err:<err>               a connection ended, other than by the tool's leave
//	<tool>.connect_error  gw:<gw>  path:<path>  err:<err>  the client ended after its last dial failed
//
// gw is the gateway's host:port, 0.0.0.0 for an empty host and 0.0.0.0:0 for a
// gateway dialed on its socket file, and path is that socket file.  err is the
// socket's error, empty when the gateway closed the connection or the client
// hung up a silent one.  -q silences the first two lines.  A native-api
// userproc's connection runs over its shm pair, and prints none.  The loop's
// goroutine alone calls a Log, but for End, which follows Run.
type Log struct {
	tool    string    // the name the lines carry: x2read, x2write
	quiet   bool      // -q
	shm     bool      // the tool is a native-api userproc
	out     io.Writer // stderr
	logins  int       // the logins so far
	drops   int       // the connections lost other than by the tool's leave
	leaving bool      // the tool leaves
}

// Options returns the x2.Options that the tool TOOL runs with, from CMD, and
// the Log of its connection.  The token is the one Token picks, with the
// cluster a gateway must announce to get it, and TOOL's no_env line when a
// principal names no cluster.  The gateways
// are the ones -gw names, or DFLT names when CMD has no -gw, unless the process
// is a native-api userproc, which x2sup started with -proc:.  The passes over
// the gateways per outage are -conn_max_retry, 6 by default, the least time
// between two dials of one gateway is -conn_backoff in seconds, 10 by default,
// and a dial has -conn_timeout seconds to answer, 10 by default, 0 waiting as
// long as the system does.  The client heartbeats and asks for pubcredit.  The
// defaults are the C++ tools'.
func Options(cmd *Cmdline, tool, dflt string) (x2.Options, *Log, error) {
	quiet, err := cmd.Bool("q")
	if err != nil {
		return x2.Options{}, nil, err
	}
	maxRetry, err := cmd.Uint32("conn_max_retry", 6)
	if err != nil {
		return x2.Options{}, nil, err
	}
	backoff, err := cmd.Seconds("conn_backoff", 10*time.Second)
	if err != nil {
		return x2.Options{}, nil, err
	}
	timeout, err := cmd.Seconds("conn_timeout", 10*time.Second)
	if err != nil {
		return x2.Options{}, nil, err
	}
	cred, err := Token(cmd, dflt)
	if err != nil {
		return x2.Options{}, nil, err
	}
	if cred.NoEnv {
		user := cmd.Str("user", "")
		if user == "" {
			user = "root"
		}
		fmt.Fprintln(os.Stderr, tool+".no_env"+algo_lib.Keyval("user", user)+
			algo_lib.Keyval("comment", "an address -gw names no cluster, so no stored token is sent; pass -env:<cluster> or set X2ENV"))
	}
	ret := x2.Options{Token: cred.Token, Env: cred.Env, Heartbeat: true, Pubcredit: true, Proc: x2.ProcArg(), ConnMaxRetry: maxRetry, ConnBackoff: backoff, ConnTimeout: timeout}
	log := &Log{tool: tool, quiet: quiet, shm: ret.Proc != "", out: os.Stderr}
	if ret.Proc == "" {
		gws, err := ResolveGw(cmd.Str("gw", ""), dflt)
		if err != nil {
			return x2.Options{}, nil, err
		}
		ret.Gw = gws
	}
	return ret, log, nil
}

// Watch returns the handler H, which also prints the line of each event that
// has one (event).
func (l *Log) Watch(h x2.Handler) x2.Handler {
	return func(c *x2.Client, ev x2.Event) {
		l.event(ev)
		h(c, ev)
	}
}

// Quiet silences the connected and disconnected lines, as -q does.
func (l *Log) Quiet() {
	l.quiet = true
}

// Logins returns the logins so far, which the report of x2read prints as
// n_connect.
func (l *Log) Logins() int {
	return l.logins
}

// Drops returns the connections lost other than by the tool's leave, which the
// report of x2read prints as n_disconnect.
func (l *Log) Drops() int {
	return l.drops
}

// Leave leaves as the tool's own end, which prints no disconnected line.
func (l *Log) Leave(c *x2.Client) {
	l.leaving = true
	c.Leave()
}

// Fail ends the run with ERR as the tool's own end, which prints no
// disconnected line.
func (l *Log) Fail(c *x2.Client, err error) {
	l.leaving = true
	c.Fail(err)
}

// End takes ERR, what Run returned, and returns the error the tool ends with.
// A client that ended on its own after its last dial failed prints that dial's
// connect_error line, whatever -q says, as lib_x2cli prints it.  A client whose
// retry budget ran out ends as the C++ tool does, with the lines it printed of
// its connection and nothing more, so End returns ErrPrinted for it.
func (l *Log) End(err error) error {
	var end *x2.EndError
	if !errors.As(err, &end) {
		return err
	}
	if end.Dial && !l.shm {
		gw, path := gwText(end.Addr)
		fmt.Fprintln(l.out, l.tool+".connect_error"+algo_lib.Keyval("gw", gw)+algo_lib.Keyval("path", path)+algo_lib.Keyval("err", errText(end.Last)))
	}
	if end.Reason == x2gen.Reason_Gateway_unreachable {
		return ErrPrinted
	}
	return err
}

// event prints the line of event EV, when it has one: the cluster_mismatch
// line of an end at a gateway that announced another cluster, the connected
// line of a login after the first, and the disconnected line of a connection that ended
// other than by the tool's leave.
func (l *Log) event(ev x2.Event) {
	switch e := ev.(type) {
	case x2.Ended:
		if e.Intended != "" {
			// lib_x2cli In_GUConnectMsg prints this line before it ends for Unauthorized
			fmt.Fprintln(l.out, l.tool+".cluster_mismatch"+algo_lib.Keyval("intended", e.Intended)+algo_lib.Keyval("announced", e.Announced)+
				algo_lib.Keyval("comment", "the gateway answers for another cluster, so the stored token stays here"))
		}
	case x2.AuthOk:
		if l.logins > 0 && !l.quiet && !l.shm {
			gw, path := gwText(e.Addr)
			fmt.Fprintln(l.out, l.tool+".connected"+algo_lib.Keyval("gw", gw)+algo_lib.Keyval("path", path))
		}
		l.logins++
	case x2.Disconnected:
		if !l.leaving && !l.quiet && !l.shm {
			gw, _ := gwText(e.Addr)
			fmt.Fprintln(l.out, l.tool+".disconnected"+algo_lib.Keyval("gw", gw)+algo_lib.Keyval("err", errText(e.Err)))
		}
		if !l.leaving {
			l.drops++
		}
	}
}

// gwText returns the gateway address ADDR, as Options.Gw names it, as
// lib_x2cli prints the address it dialed: the host:port, with 0.0.0.0 for an
// empty host, and the socket file in PATH, with a host:port of all zeros.
func gwText(addr string) (hostport, path string) {
	hostport = addr
	switch {
	case strings.ContainsRune(addr, '/'):
		hostport, path = "0.0.0.0:0", addr
	case strings.HasPrefix(addr, ":"):
		hostport = "0.0.0.0" + addr
	}
	return hostport, path
}

// errText returns what lib_x2cli prints for the socket error ERR: the errno's
// text as strerror spells it, a timeout for a dial the client gave up on, and
// nothing for a connection the gateway closed or the client hung up.
func errText(err error) string {
	var errno syscall.Errno
	switch {
	case err == nil || errors.Is(err, io.EOF):
		return ""
	case errors.Is(err, context.Canceled) || errors.Is(err, context.DeadlineExceeded):
		errno = syscall.ETIMEDOUT
	case !errors.As(err, &errno):
		return err.Error()
	}
	// Go spells glibc's text in lower case
	text := errno.Error()
	return strings.ToUpper(text[:1]) + text[1:]
}

// StopOnSignal returns the input that calls STOP at SIGTERM or SIGUSR1, as a
// C++ tool's signal handler asks its main loop to end, and the function that
// ends the signals' delivery once the loop returned.  x2sup stops a userproc
// with SIGTERM.
func StopOnSignal(stop func(*x2.Client)) (*x2.Input, func()) {
	sig := make(chan os.Signal, 1)
	signal.Notify(sig, syscall.SIGTERM, syscall.SIGUSR1)
	return x2.Chan(sig, func(c *x2.Client, _ os.Signal) { stop(c) }, nil), func() { signal.Stop(sig) }
}
