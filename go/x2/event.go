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
// Source: go/x2/event.go
//

package x2

import (
	"fmt"

	x2gen "algox2/go/gen/x2"
)

// Event is one event of the x2cli library, which the loop hands the app's
// handler: one of the types below and no other.  Each holds the UA message of
// the generated codec that txt/x2/x2cli.md defines, and reads the message's
// fields through it, so an Opened's eof is e.Eof.  AuthOk, Disconnected and
// Unreachable also carry what the loop knows of the transport, which the
// contract leaves out.  The byte slices an event holds are valid only during
// the handler's call.
type Event interface {
	event()
}

// AuthOk: the connection logged in, the first time and after each reconnect.
// Addr is the gateway address the loop dialed, from Options.Gw, or "" for a
// gateway it knows no address of.
type AuthOk struct {
	*x2gen.UAAuthOkMsg
	Addr string
}

// Opened: an open answered one stream; Reopen says the open held it before,
// and Write that the answer is of the write role.
type Opened struct{ *x2gen.UAOpenedMsg }

// OpenEnd: an open ended, once every stream it selected was answered.
type OpenEnd struct{ *x2gen.UAOpenEndMsg }

// Records: a fetch delivered one record; EachMessage walks its messages.
type Records struct{ *x2gen.UARecordsMsg }

// Gap: a range of the stream a fetch reads holds no record for its reader:
// retention freed it, or the reader may not read its keys.
type Gap struct{ *x2gen.UAGapMsg }

// FetchEnd: a fetch ended, its range delivered or ended early.
type FetchEnd struct{ *x2gen.UAFetchEndMsg }

// SyncEnd: a sync ended, answered or not.
type SyncEnd struct{ *x2gen.UASyncEndMsg }

// WriteEnd: the gateway ended the write role of an open.
type WriteEnd struct{ *x2gen.UAWriteEndMsg }

// Closed: the app's close was answered, or the gateway closed the stream.
type Closed struct{ *x2gen.UAClosedMsg }

// Acked: a publish with an ack took its positions.
type Acked struct{ *x2gen.UAAckedMsg }

// Rejected: the gateway rejected a publish.
type Rejected struct{ *x2gen.UARejectedMsg }

// PubRoom: pubcredit has room again for a stream a publish was refused on.
type PubRoom struct{ *x2gen.UAPubRoomMsg }

// Appmsg: a layout the app registered got its cluster type number, or a
// refusal that says why it has none.  It comes once for each layout.
type Appmsg struct{ *x2gen.UAAppmsgMsg }

// GwError: the gateway refused a request or reported an error.
type GwError struct{ *x2gen.UAGwErrorMsg }

// GwMsg: a gateway message the x2cli library does not consume, whole.
type GwMsg struct{ *x2gen.UAGwMsg }

// Disconnected: the connection that was up is gone; the x2cli library dials
// again.  Addr is the gateway address of the connection, as AuthOk names it,
// and Err the error that ended it: the socket's, io.EOF when the gateway closed
// it, and nil when the x2cli library hung it up.
type Disconnected struct {
	*x2gen.UADisconnectedMsg
	Addr string
	Err  error
}

// Unreachable: every gateway failed once and no login came yet.  It comes
// once, and the dials go on.  Why names the last failure, an
// x2gen.UAUnreachableMsg_why_ constant, and Err is its error.
type Unreachable struct {
	*x2gen.UAUnreachableMsg
	Err error
}

// Ended: the x2cli library ended for good; Run returns after this event.
// Intended, set only when a gateway's connect answer named a cluster other
// than Options.Env, is Options.Env, and Announced is the cluster the answer
// named.
type Ended struct {
	*x2gen.UAEndedMsg
	Intended  string
	Announced string
}

func (AuthOk) event()       {}
func (Opened) event()       {}
func (OpenEnd) event()      {}
func (Records) event()      {}
func (Gap) event()          {}
func (FetchEnd) event()     {}
func (SyncEnd) event()      {}
func (WriteEnd) event()     {}
func (Closed) event()       {}
func (Acked) event()        {}
func (Rejected) event()     {}
func (PubRoom) event()      {}
func (Appmsg) event()       {}
func (GwError) event()      {}
func (GwMsg) event()        {}
func (Disconnected) event() {}
func (Unreachable) event()  {}
func (Ended) event()        {}

// eventOf returns the Event that holds M, a UA message that the x2cli library
// made, with what the loop knows of the transport as the x2cli library makes
// it: the current connection's address on a login, and the last failure on a
// lost connection and on Unreachable.  The x2cli library makes only the
// messages above, so any other M is a defect of this package.
func (l *loop) eventOf(m any) Event {
	switch m := m.(type) {
	case *x2gen.UAAuthOkMsg:
		ret := AuthOk{UAAuthOkMsg: m}
		if l.cur != nil {
			ret.Addr = l.cur.addr
		}
		return ret
	case *x2gen.UAOpenedMsg:
		return Opened{m}
	case *x2gen.UAOpenEndMsg:
		return OpenEnd{m}
	case *x2gen.UARecordsMsg:
		return Records{m}
	case *x2gen.UAGapMsg:
		return Gap{m}
	case *x2gen.UAFetchEndMsg:
		return FetchEnd{m}
	case *x2gen.UASyncEndMsg:
		return SyncEnd{m}
	case *x2gen.UAWriteEndMsg:
		return WriteEnd{m}
	case *x2gen.UAClosedMsg:
		return Closed{m}
	case *x2gen.UAAckedMsg:
		return Acked{m}
	case *x2gen.UARejectedMsg:
		return Rejected{m}
	case *x2gen.UAPubRoomMsg:
		return PubRoom{m}
	case *x2gen.UAAppmsgMsg:
		return Appmsg{m}
	case *x2gen.UAGwErrorMsg:
		return GwError{m}
	case *x2gen.UAGwMsg:
		return GwMsg{m}
	case *x2gen.UADisconnectedMsg:
		return Disconnected{UADisconnectedMsg: m, Addr: l.lastAddr, Err: l.lastErr}
	case *x2gen.UAUnreachableMsg:
		return Unreachable{UAUnreachableMsg: m, Err: l.lastErr}
	case *x2gen.UAEndedMsg:
		ret := Ended{UAEndedMsg: m}
		ret.Intended, ret.Announced = l.cli.Mismatch()
		return ret
	}
	panic(fmt.Sprintf("x2: the x2cli library made %T, which is no event", m))
}
