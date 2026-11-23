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
// Source: go/internal/x2tool/refusal.go
//

// The lines a C++ tool prints when the gateway refuses it.
//
// A C++ tool runs lib_x2cli under the error policy exit.  A refused record ends
// x2write with an x2write.reject line, an error the gateway sends ends either
// tool with a <tool>.gw_error line, and a stream that the gateway closes under
// the tool prints a <tool>.stream_closed line.  A test reads these lines, so
// the Go tools print them as the C++ tools do: the stream_closed line on
// stdout, and the others on stderr.

package x2tool

import (
	"errors"
	"fmt"
	"strconv"

	"algox2/go/algo_lib"
	x2gen "algox2/go/gen/x2"
	"algox2/go/x2"
)

// ErrPrinted ends a tool that printed the line that says why it ended, or that
// ends as the C++ tool does with no line of its own, so its main exits with code
// 1 and prints nothing more.
var ErrPrinted = errors.New("the tool printed why it ended")

// RejectLine returns the line that the C++ tool TOOL prints when the gateway
// refuses the record M names.
func RejectLine(tool string, m x2.Rejected) string {
	return fmt.Sprintf("%s.reject  stream_id:%s  seq:%d  reason:%s  comment:%s", tool,
		StreamIdString(m.StreamId), m.Beg, algo_lib.SsimVal(x2gen.Reason_Print(m.Reason.Value)),
		strconv.Quote("publish rejected; not recoverable"))
}

// StreamClosedLine returns the line that the C++ tool TOOL prints when the
// gateway closes stream SID under it for REASON, an x2 Closereason.
func StreamClosedLine(tool string, sid x2gen.StreamId, reason uint8) string {
	return fmt.Sprintf("%s.stream_closed  stream_id:%s  reason:%s", tool, StreamIdString(sid), algo_lib.SsimVal(x2gen.Closereason_Print(reason)))
}

// GwErrorLine returns the line that the C++ tool TOOL prints for an error the
// gateway sent, for REASON, an x2 Reason, with TEXT.
func GwErrorLine(tool string, reason uint16, text []byte) string {
	return fmt.Sprintf("%s.gw_error  reason:%s  text:%s", tool, algo_lib.SsimVal(x2gen.Reason_Print(reason)), algo_lib.SsimVal(string(text)))
}

// nullId is the null stream id, every axis absent: each of its axes holds the
// value that marks the axis absent.
var nullId = func() x2gen.StreamId {
	var ret x2gen.StreamId
	ret.Init()
	return ret
}()

// StreamIdString returns ID in the Dewey form part[.stream[.lane]] that the C++
// code prints (lib_prot x2::StreamId_Print): an absent axis prints as x, and
// absent trailing axes are left out, so a null id prints as x.
func StreamIdString(id x2gen.StreamId) string {
	ret := "x"
	if id.Part() != nullId.Part() {
		ret = strconv.Itoa(int(id.Part()))
	}
	switch {
	case id.Stream() != nullId.Stream():
		ret += "." + strconv.FormatUint(id.Stream(), 10)
	case id.Lane() != nullId.Lane():
		ret += ".x"
	}
	if id.Lane() != nullId.Lane() {
		ret += "." + strconv.Itoa(int(id.Lane()))
	}
	return ret
}

// RefusalText returns the error text of a request VERB that the x2cli library
// refused with R, the refusal's why by name.
func RefusalText(verb string, r *x2.Refusal) string {
	return fmt.Sprintf("x2: refused: the x2cli library refused the %s, why %s", verb, x2gen.Refusal_why_Print(r.Why))
}
