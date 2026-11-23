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
// Source: go/x2/admin.go
//

package x2

import (
	"encoding/binary"
	"errors"
	"fmt"
	"strconv"
	"strings"

	"algox2/go/algo_lib"
	x2gen "algox2/go/gen/x2"
)

// Admin creates path entries and edits their ACLs with the cluster commands
// that x2cli sends: path -create and acl.  It runs in the loop beside the app,
// as txt/rule/sdk.md places a type that keeps state for the app.  Each call
// sends one command through Client.Send under the request id the app picks,
// and returns at once.  A call under the id of a command in flight returns a
// Refusal with why in_use.  The app hands every event to Handle, which returns the
// commands that the event ended, each with the gateway's verdict.
//
// A create of a name that is already there succeeds, so an app whose token may
// create can create its streams on every AuthOk; a read-only token is refused
// even then.  A lost connection ends every command in flight with
// ErrAdminLost, since the gateway drops the answer with the connection.
type Admin struct {
	cmd   map[x2gen.RequestId]*adminCmd
	ended []AdminEnd
}

// adminCmd is a command in flight: its line, the stderr text the gateway
// returned for it, and the status of its x2rest.Cmdstat footer.
type adminCmd struct {
	line   string
	stderr strings.Builder
	status int32
}

// AdminEnd is a command that ended: its request id, and nil or the error that
// says why it failed.
type AdminEnd struct {
	RequestId x2gen.RequestId
	Err       error
}

// AdminError is a command that the cluster refused.  Line is the command line
// that Admin sent, Status the command's status, and Text what the cluster
// printed on stderr for it.
type AdminError struct {
	Line   string
	Status int32
	Text   string
}

func (e *AdminError) Error() string {
	return fmt.Sprintf("x2: %s: status %d: %s", e.Line, e.Status, strings.TrimSpace(e.Text))
}

// ErrAdminLost ends a command whose connection was lost before the gateway
// answered.  The command may have run, and a create or an ACL edit is safe to
// send again.
var ErrAdminLost = errors.New("x2: the connection was lost before the command ended")

// CreateStream creates the stream PATH, under request id ID.
func (a *Admin) CreateStream(c *Client, id x2gen.RequestId, path string) *Refusal {
	return a.send(c, id, "path "+algo_lib.SsimVal(path)+" -create")
}

// CreateDir creates the directory PATH, under request id ID.
func (a *Admin) CreateDir(c *Client, id x2gen.RequestId, path string) *Refusal {
	return a.send(c, id, "path "+algo_lib.SsimVal(path)+" -create -t:dir")
}

// CreatePart creates the directory PATH holding NPART partition streams, which
// a directory open reads as one partitioned stream, under request id ID.
func (a *Admin) CreatePart(c *Client, id x2gen.RequestId, path string, npart uint32) *Refusal {
	return a.send(c, id, "path "+algo_lib.SsimVal(path)+" -create -npart:"+strconv.FormatUint(uint64(npart), 10))
}

// CreateIndex declares the index ADDR, a stream and its index name as
// <stream>:<index>, over each field of FIELD, under request id ID.  A field of
// an app's message is <schemaid>/<field>, the id of its layout and the field's
// name, and an index keeps every field it names under one key.
func (a *Admin) CreateIndex(c *Client, id x2gen.RequestId, addr string, field ...string) *Refusal {
	line := "index " + algo_lib.SsimVal(addr) + " -create"
	for _, f := range field {
		line += " -field:" + algo_lib.SsimVal(f)
	}
	return a.send(c, id, line)
}

// AclAdd sets the rule of principal USER on PATH to PERM, under request id ID.
// PERM adds bits with + and takes them away with -, as "+rw" or "-c".  A % in
// PATH names every entry the pattern matches.
func (a *Admin) AclAdd(c *Client, id x2gen.RequestId, path, user, perm string) *Refusal {
	return a.send(c, id, "acl "+algo_lib.SsimVal(path)+" -addperm:"+algo_lib.SsimVal(user+":"+perm))
}

// AclDel removes the rule of principal USER from PATH, under request id ID.
func (a *Admin) AclDel(c *Client, id x2gen.RequestId, path, user string) *Refusal {
	return a.send(c, id, "acl "+algo_lib.SsimVal(path)+" -delperm:"+algo_lib.SsimVal(user))
}

// send sends LINE as a UGCmdMsg under ID, and holds the command until its
// GUEndRequestMsg.  It refuses an ID that names a held command with why in_use,
// and a refused send holds nothing.
func (a *Admin) send(c *Client, id x2gen.RequestId, line string) *Refusal {
	if a.cmd[id] != nil {
		return &Refusal{Why: x2gen.Refusal_why_in_use}
	}
	msg := x2gen.UGCmdMsg{RequestId: id, Payload: []byte(line)}
	buf := make([]byte, msg.Size())
	msg.Encode(buf)
	ret := c.Send(buf)
	if ret == nil {
		if a.cmd == nil {
			a.cmd = map[x2gen.RequestId]*adminCmd{}
		}
		a.cmd[id] = &adminCmd{line: line}
	}
	return ret
}

// Handle reads EV and returns the commands it ended.  A GUCmdOutputMsg adds to
// its command's verdict, a GUEndRequestMsg ends the command, and Disconnected
// and Ended end every command in flight.  The slice is valid until the next
// call.
func (a *Admin) Handle(ev Event) []AdminEnd {
	a.ended = a.ended[:0]
	switch e := ev.(type) {
	case GwMsg:
		a.gwMsg(e.Msg)
	case Disconnected, Ended:
		for id := range a.cmd {
			a.ended = append(a.ended, AdminEnd{RequestId: id, Err: ErrAdminLost})
			delete(a.cmd, id)
		}
	}
	return a.ended
}

// gwMsg reads the gateway message FRAME when it answers a held command.
func (a *Admin) gwMsg(frame []byte) {
	switch binary.LittleEndian.Uint32(frame) {
	case x2gen.GUCmdOutputMsg_Type:
		var out x2gen.GUCmdOutputMsg
		if out.Decode(frame) == nil {
			if cmd := a.cmd[out.RequestId]; cmd != nil {
				cmd.output(string(out.Logcat), string(out.Text))
			}
		}
	case x2gen.GUEndRequestMsg_Type:
		var end x2gen.GUEndRequestMsg
		if end.Decode(frame) == nil {
			if cmd := a.cmd[end.RequestId]; cmd != nil {
				a.ended = append(a.ended, AdminEnd{RequestId: end.RequestId, Err: cmd.err()})
				delete(a.cmd, end.RequestId)
			}
		}
	}
}

// output adds one GUCmdOutputMsg of log category LOGCAT and text TEXT to the
// command: stderr text is kept for the error, and the status of an
// x2rest.Cmdstat line on stdout is the command's verdict.
func (cmd *adminCmd) output(logcat, text string) {
	switch logcat {
	case "stderr":
		cmd.stderr.WriteString(text)
	case "stdout":
		for _, line := range strings.Split(text, "\n") {
			tup := algo_lib.ReadTuple(line)
			if tup.Head == "x2rest.Cmdstat" {
				status, err := strconv.ParseInt(tup.Get("status"), 10, 32)
				if err != nil {
					status = -1
				}
				cmd.status = int32(status)
			}
		}
	}
}

// err returns nil for a command whose status is 0, and its AdminError
// otherwise.
func (cmd *adminCmd) err() error {
	var ret error
	if cmd.status != 0 {
		ret = &AdminError{Line: cmd.line, Status: cmd.status, Text: cmd.stderr.String()}
	}
	return ret
}
