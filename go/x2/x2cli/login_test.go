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
// Source: go/x2/x2cli/login_test.go
//

// The login answer unavailable, a valid credential the cluster admits no login
// for now, which the x2cli library takes as a lost connection.

package x2cli

import (
	"fmt"
	"strings"
	"testing"

	"algox2/go/gen/ams"
	"algox2/go/gen/lib_x2prot"
	"algox2/go/gen/x2"
)

// orders returns the orders and the events the library made since the last
// take, as words: Dial, Hangup, and the name of each event, such as
// Disconnected.  A frame to the gateway is left out.
func orders(c *X2cli) string {
	var words []string
	for _, out := range c.Take() {
		switch out.Kind {
		case OutDial:
			words = append(words, "Dial")
		case OutHangup:
			words = append(words, "Hangup")
		case OutEvent:
			word := strings.TrimSuffix(strings.TrimPrefix(fmt.Sprintf("%T", out.Event), "*x2.UA"), "Msg")
			if end, ok := out.Event.(*x2.UAEndedMsg); ok {
				word = fmt.Sprintf("%s%d", word, end.Reason.Value)
			}
			words = append(words, word)
		}
	}
	return strings.Join(words, " ")
}

// answerLogin answers the dial and the connect, then the login with STATUS, and
// returns what the library made after the login answer.
func answerLogin(c *X2cli, status uint8) string {
	c.Dialed(true)
	var connect x2.GUConnectMsg
	connect.Init()
	connect.Signature.Signature = lib_x2prot.Client_Signature
	buf := make([]byte, connect.Size())
	connect.Encode(buf)
	c.Frame(buf)
	c.Take()
	var auth x2.GUAuthMsg
	auth.Status.Value = status
	buf = make([]byte, auth.Size())
	auth.Encode(buf)
	c.Frame(buf)
	return orders(c)
}

// Answer the login unavailable, and check that the x2cli library hangs up and
// dials again within its retry budget, then logs in or ends Gateway
// unreachable:
// 1. Start with one gateway, conn_max_retry 1 and a backoff of a second, and
// answer the login unavailable.  Check Hangup and Disconnected, and no end.
// 2. Tick past the backoff, and check the Dial.
// 3. Answer the login with success, and check AuthOk.
// 4. Do it again with a second unavailable, and check that the pass spent the
// budget: Ended with Gateway unreachable, not Unauthorized.
func TestUnavailableLoginRedials(t *testing.T) {
	for _, c := range []struct {
		last uint8
		want string
	}{
		{x2.AuthStatus_success, "AuthOk"},
		{x2.AuthStatus_unavailable, fmt.Sprintf("Hangup Disconnected Ended%d", x2.Reason_Gateway_unreachable)},
	} {
		cli := New(Config{ProcId: ams.ProcId{Value: 7}, ConnMaxRetry: 1, ConnBackoff: 1e9})
		cli.Tick(1e9)
		cli.Start()
		if got := orders(cli); got != "Dial" {
			t.Fatalf("start: got %q", got)
		}
		got := answerLogin(cli, x2.AuthStatus_unavailable)
		if !strings.HasPrefix(got, "Hangup Disconnected") || strings.Contains(got, "Ended") {
			t.Fatalf("first unavailable: got %q", got)
		}
		cli.Tick(2.1e9)
		if got := orders(cli); got != "Dial" {
			t.Fatalf("after the backoff: got %q", got)
		}
		if got := answerLogin(cli, c.last); got != c.want {
			t.Errorf("second answer %d: got %q, want %q", c.last, got, c.want)
		}
	}
}
