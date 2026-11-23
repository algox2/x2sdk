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
// Source: go/cmd/gox2write/main_test.go
//

package main

import (
	"bytes"
	"errors"
	"io"
	"strings"
	"testing"
	"time"

	x2gen "algox2/go/gen/x2"
	"algox2/go/internal/fakegw"
	"algox2/go/internal/x2tool"
	"algox2/go/x2/x2cli"
)

// stream is the stream every test here writes.
const stream = "/public/client/w3"

// The comments of the two lines a reopen prints.
const (
	unverified = `  comment:"a lane eof counts every writer, so this resume cannot confirm the stream is whole"`
	gap        = `  comment:"records published into the outage reached no sequencer"`
)

// startWriter starts the tool against GW, with no backoff between dials, and
// returns the pipe its input comes from, its stderr, and the channel that
// Run's error comes on.  The test reads the stderr once that error came.
func startWriter(t *testing.T, gw *fakegw.Gw) (*io.PipeWriter, *bytes.Buffer, chan error) {
	t.Helper()
	cmd, err := x2tool.Parse([]string{"-gw:127.0.0.1:1", "-q", "-conn_backoff:0", "-token:t"}, []string{"gw", "q", "conn_backoff", "token"})
	if err != nil {
		t.Fatal(err)
	}
	opts, log, err := x2tool.Options(cmd, "x2write", "lb")
	if err != nil {
		t.Fatal(err)
	}
	opts.Dialer = gw.Dialer
	var stderr bytes.Buffer
	w := &writer{log: log, stream: stream, stdout: io.Discard, stderr: &stderr}
	pr, pw := io.Pipe()
	done := make(chan error, 1)
	go func() {
		done <- w.run(opts, pr)
	}()
	t.Cleanup(func() { pw.Close() })
	return pw, &stderr, done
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

// waitRecords waits until GW holds RECS on the stream.
func waitRecords(t *testing.T, gw *fakegw.Gw, recs ...string) {
	t.Helper()
	want := strings.Join(recs, " ")
	waitFor(t, "records "+want, func() bool { return strings.Join(gw.Records(stream), " ") == want })
}

// waitReopen waits until the tool sent its open for the Nth time, so it knows
// the connection it published on is gone.
func waitReopen(t *testing.T, gw *fakegw.Gw, n int) {
	t.Helper()
	waitFor(t, "reopen", func() bool { return gw.Count(x2gen.UGOpenStreamMsg_Type) >= n })
}

func TestMain(m *testing.M) {
	x2cli.Check = true
	m.Run()
}

// Publish a line, cut the connection, and publish a second line, and check that
// the tool takes the reopen at its event, says it cannot verify the resume, and
// publishes on from the eof:
// 1. Write a, and wait until the gateway holds it.
// 2. Cut the connection, and wait until the tool opens the stream again.
// 3. Write b and end the input.
// 4. Check that the run ended once the close was answered, that stderr holds
// the resume_unverified line at eof 1, and that the stream holds a and b.
func TestLaneResume(t *testing.T) {
	gw := fakegw.New(t)
	in, stderr, done := startWriter(t, gw)
	io.WriteString(in, "a\n")
	waitRecords(t, gw, "a")
	gw.Cut()
	waitReopen(t, gw, 2)
	io.WriteString(in, "b\n")
	in.Close()
	if err := ended(t, done); err != nil {
		t.Fatalf("the run failed: %v", err)
	}
	if got, want := stderr.String(), "x2write.resume_unverified  name:"+stream+"  held:1  sent:1"+unverified+"\n"; got != want {
		t.Errorf("stderr holds %q, want %q", got, want)
	}
	waitRecords(t, gw, "a", "b")
}

// Publish a line, let another writer raise the eof, cut the connection, and
// publish a second line, and check that the line goes at the reopen's eof:
// 1. Write a, and wait until the gateway holds it.
// 2. Put x on the stream as another writer would, cut the connection, and wait
// until the tool opens the stream again.
// 3. Write b and end the input.
// 4. Check the resume_unverified line, held 2 and sent 1, and that the stream
// holds a, x and b.
func TestLaneResumePastAnotherWriter(t *testing.T) {
	gw := fakegw.New(t)
	in, stderr, done := startWriter(t, gw)
	io.WriteString(in, "a\n")
	waitRecords(t, gw, "a")
	gw.Put(stream, "x")
	gw.Cut()
	waitReopen(t, gw, 2)
	io.WriteString(in, "b\n")
	in.Close()
	if err := ended(t, done); err != nil {
		t.Fatalf("the run failed: %v", err)
	}
	if got, want := stderr.String(), "x2write.resume_unverified  name:"+stream+"  held:2  sent:1"+unverified+"\n"; got != want {
		t.Errorf("stderr holds %q, want %q", got, want)
	}
	waitRecords(t, gw, "a", "x", "b")
}

// Publish two lines, lose the second with the connection, and check that the
// tool ends at the reopen's event with the gap line:
// 1. Write a and b, and wait until the gateway holds both.
// 2. Keep only a on the stream, as a gateway does whose last record went with
// the link, and cut the connection.
// 3. Check that the run ends with the tool's own line, that stderr holds the
// gap line, held 1 and sent 2, and that the tool published nothing more.
func TestLaneGap(t *testing.T) {
	gw := fakegw.New(t)
	in, stderr, done := startWriter(t, gw)
	io.WriteString(in, "a\nb\n")
	waitRecords(t, gw, "a", "b")
	gw.Truncate(stream, 1)
	gw.Cut()
	if err := ended(t, done); !errors.Is(err, x2tool.ErrPrinted) {
		t.Fatalf("the run ended with %v, want the tool's own line", err)
	}
	if got, want := stderr.String(), "x2write.gap  name:"+stream+"  held:1  sent:2  nrecord:1"+gap+"\n"; got != want {
		t.Errorf("stderr holds %q, want %q", got, want)
	}
	waitRecords(t, gw, "a")
}

// Run the tool against a gateway that refuses the open, and check that it ends
// with the gateway's error, printed as the C++ x2write prints it.
func TestRefusedOpen(t *testing.T) {
	gw := fakegw.New(t)
	gw.Refuse[stream] = true
	_, stderr, done := startWriter(t, gw)
	if err := ended(t, done); !errors.Is(err, x2tool.ErrPrinted) {
		t.Fatalf("the run ended with %v, want the tool's own line", err)
	}
	if got, want := stderr.String(), "x2write.gw_error  reason:\"Bad stream name\"  text:"+stream+"\n"; got != want {
		t.Errorf("stderr holds %q, want %q", got, want)
	}
}
