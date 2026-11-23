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
// Source: go/x2/admin_test.go
//

package x2

import (
	"errors"
	"reflect"
	"strings"
	"testing"
	"time"

	x2gen "algox2/go/gen/x2"
	"algox2/go/internal/fakegw"
)

// adminRun runs the loop against GW with an Admin in the handler, and returns
// the channel of the commands it ended and the channel of the app's requests.
func adminRun(t *testing.T, gw *fakegw.Gw) (chan AdminEnd, chan func(c *Client, a *Admin)) {
	ends := make(chan AdminEnd, 64)
	reqc := make(chan func(c *Client, a *Admin))
	authc := make(chan struct{}, 1)
	var a Admin
	go Run(Options{Dialer: gw.Dialer}, func(c *Client, ev Event) {
		for _, e := range a.Handle(ev) {
			ends <- e
		}
		if _, ok := ev.(AuthOk); ok {
			authc <- struct{}{}
		}
	}, Chan(reqc, func(c *Client, f func(c *Client, a *Admin)) { f(c, &a) }, nil))
	select {
	case <-authc:
	case <-time.After(5 * time.Second):
		t.Fatal("no AuthOk came")
	}
	return ends, reqc
}

// adminEnd returns the next command that ENDS reports, and fails the test when
// none comes within 5s.
func adminEnd(t *testing.T, ends chan AdminEnd) AdminEnd {
	t.Helper()
	var ret AdminEnd
	select {
	case ret = <-ends:
	case <-time.After(5 * time.Second):
		t.Fatal("no command ended")
	}
	return ret
}

// Send each Admin call, and check that each one sends its command line, that a
// command the cluster refuses ends with an AdminError carrying its stderr text,
// and that the others end with no error:
// 1. Make the gateway refuse the create of /public/missing/x.
// 2. Call every Admin call, the refused create among them.
// 3. Check that the gateway received the five command lines in order.
// 4. Check that every command but the refused one ended with no error.
// 5. Check that the refused one ended with status 1 and the stderr text.
func TestAdminCommands(t *testing.T) {
	gw := fakegw.New(t)
	gw.CmdFail["path /public/missing/x -create"] = "path: parent path does not exist: /public/missing"
	ends, reqc := adminRun(t, gw)
	reqc <- func(c *Client, a *Admin) {
		a.CreateStream(c, c.RequestId(1), "/public/orders")
		a.CreateDir(c, c.RequestId(2), "/public/eu")
		a.CreatePart(c, c.RequestId(3), "/public/lb", 8)
		a.AclAdd(c, c.RequestId(4), "/public/orders", "bob", "+rw")
		a.AclDel(c, c.RequestId(5), "/public/orders", "bob")
		a.CreateStream(c, c.RequestId(6), "/public/missing/x")
	}
	got := map[uint64]error{}
	for i := 0; i < 6; i++ {
		e := adminEnd(t, ends)
		got[e.RequestId.Value] = e.Err
	}
	want := []string{
		"path /public/orders -create",
		"path /public/eu -create -t:dir",
		"path /public/lb -create -npart:8",
		"acl /public/orders -addperm:bob:+rw",
		"acl /public/orders -delperm:bob",
		"path /public/missing/x -create",
	}
	if !reflect.DeepEqual(gw.Cmds(), want) {
		t.Errorf("the gateway received %q, want %q", gw.Cmds(), want)
	}
	for v := uint64(1); v <= 5; v++ {
		if got[v] != nil {
			t.Errorf("command %d ended with %v, want no error", v, got[v])
		}
	}
	var ae *AdminError
	if !errors.As(got[6], &ae) || ae.Status != 1 || !strings.Contains(ae.Text, "parent path does not exist") {
		t.Errorf("the refused create ended with %v, want status 1 and the stderr text", got[6])
	}
}

// Lose the connection while a command waits for its answer, and check that the
// command ends with ErrAdminLost:
// 1. Make the gateway leave every command unanswered.
// 2. Create a stream, and cut the connection once the gateway received it.
// 3. Check that the create ended with ErrAdminLost.
func TestAdminLost(t *testing.T) {
	gw := fakegw.New(t)
	gw.HoldCmd = true
	ends, reqc := adminRun(t, gw)
	reqc <- func(c *Client, a *Admin) {
		a.CreateStream(c, c.RequestId(1), "/public/orders")
	}
	waitFor(t, "the gateway receives the command", func() bool { return gw.Count(x2gen.UGCmdMsg_Type) == 1 })
	gw.Cut()
	e := adminEnd(t, ends)
	if e.RequestId.Value != 1 || !errors.Is(e.Err, ErrAdminLost) {
		t.Errorf("the create ended as %+v, want ErrAdminLost", e)
	}
}

// Send a second command under the id of one in flight, and check that Admin
// refuses it before sending:
// 1. Make the gateway leave every command unanswered.
// 2. Create a stream under id 1, then a directory under the same id.
// 3. Check that the first call went out.
// 4. Check that the second returned why in_use and sent nothing.
func TestAdminIdInUse(t *testing.T) {
	gw := fakegw.New(t)
	gw.HoldCmd = true
	_, reqc := adminRun(t, gw)
	refc := make(chan [2]*Refusal, 1)
	reqc <- func(c *Client, a *Admin) {
		first := a.CreateStream(c, c.RequestId(1), "/public/orders")
		refc <- [2]*Refusal{first, a.CreateDir(c, c.RequestId(1), "/public/eu")}
	}
	ref := <-refc
	if ref[0] != nil || ref[1] == nil || ref[1].Why != x2gen.Refusal_why_in_use {
		t.Errorf("the calls returned %v and %v, want nil and why in_use", ref[0], ref[1])
	}
	waitFor(t, "the gateway receives the command", func() bool { return len(gw.Cmds()) == 1 })
	if want := []string{"path /public/orders -create"}; !reflect.DeepEqual(gw.Cmds(), want) {
		t.Errorf("the gateway received %q, want %q", gw.Cmds(), want)
	}
}

// adminFrame returns MSG encoded as the frame of a GwMsg event.
func adminFrame(msg interface {
	Size() int
	Encode([]byte) int
}) GwMsg {
	buf := make([]byte, msg.Size())
	msg.Encode(buf)
	return GwMsg{&x2gen.UAGwMsg{Msg: buf}}
}

// Answer a command with stderr text and status 0, as x2gw answers a command
// that succeeded with a notice, and check that the command ends with no error:
// 1. Make the gateway leave every command unanswered.
// 2. Create a stream under id 1.
// 3. Hand the Admin a notice on stderr, status 0 on stdout, and the end.
// 4. Check that the create ended with no error.
func TestAdminNotice(t *testing.T) {
	gw := fakegw.New(t)
	gw.HoldCmd = true
	_, reqc := adminRun(t, gw)
	endc := make(chan []AdminEnd, 1)
	reqc <- func(c *Client, a *Admin) {
		id := c.RequestId(1)
		a.CreateStream(c, id, "/public/orders")
		a.Handle(adminFrame(&x2gen.GUCmdOutputMsg{RequestId: id, Logcat: []byte("stderr"), Text: []byte("path: already exists: /public/orders\n")}))
		a.Handle(adminFrame(&x2gen.GUCmdOutputMsg{RequestId: id, Logcat: []byte("stdout"), Text: []byte("x2rest.Cmdstat  lines:0  status:0  benign:N\n")}))
		endc <- append([]AdminEnd(nil), a.Handle(adminFrame(&x2gen.GUEndRequestMsg{RequestId: id}))...)
	}
	ends := <-endc
	if len(ends) != 1 || ends[0].RequestId.Value != 1 || ends[0].Err != nil {
		t.Errorf("the create ended as %+v, want one end with no error", ends)
	}
}
