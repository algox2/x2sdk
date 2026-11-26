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
// Source: go/x2/layout_test.go
//
// The layout store, driven through the loop against the fake gateway.  The
// store's write path also runs against a cluster in step goclient of x2test x2_client.func.

package x2

import (
	"testing"
	"time"

	"algox2/go/gen/algo"
	x2gen "algox2/go/gen/x2"
	"algox2/go/internal/fakegw"
	"algox2/go/lib_x2prot"
)

// storeOpen is the request id value that the tests make each store with.
const storeOpen = 1 << 29

// runStore runs the loop on GW with a store of schemaLayout in the handler.
// It returns the channel of the events the store hands the app, and a function
// that runs a function on the loop and waits for it.
func runStore(t *testing.T, gw *fakegw.Gw) (chan Event, func(f func(c *Client))) {
	store, err := NewLayoutStore(storeOpen, schemaLayout)
	if err != nil {
		t.Fatal(err)
	}
	evc := make(chan Event, 64)
	reqc := make(chan func(c *Client))
	go Run(Options{Dialer: gw.Dialer, ConnMaxRetry: 5}, func(c *Client, ev Event) {
		for _, e := range store.Handle(c, ev) {
			evc <- e
		}
	}, Chan(reqc, func(c *Client, f func(c *Client)) { f(c) }, nil))
	t.Cleanup(func() {
		select {
		case reqc <- func(c *Client) { c.Leave() }:
		case <-time.After(time.Second):
		}
	})
	do := func(f func(c *Client)) {
		done := make(chan struct{})
		reqc <- func(c *Client) {
			f(c)
			close(done)
		}
		<-done
	}
	return evc, do
}

// awaitAppmsg returns the first Appmsg on EVC, and the events before it.
func awaitAppmsg(t *testing.T, evc chan Event) (Appmsg, []Event) {
	var seen []Event
	for timeout := time.After(5 * time.Second); ; {
		select {
		case ev := <-evc:
			if a, ok := ev.(Appmsg); ok {
				return a, seen
			}
			seen = append(seen, ev)
		case <-timeout:
			t.Fatalf("no Appmsg came; the app saw %+v", seen)
		}
	}
}

// awaitTrue waits for COND, and fails the test with WHAT when it stays false.
func awaitTrue(t *testing.T, what string, cond func() bool) {
	for deadline := time.Now().Add(5 * time.Second); !cond(); {
		if time.Now().After(deadline) {
			t.Fatalf("timed out waiting for %s", what)
		}
		time.Sleep(5 * time.Millisecond)
	}
}

// checkRegistered checks that the gateway received the one command that
// registers schemaLayout, and that APPMSG names the layout.
func checkRegistered(t *testing.T, gw *fakegw.Gw, appmsg Appmsg) {
	id := lib_x2prot.SchemaIdText(schemaLayoutId())
	if cmds := gw.Cmds(); len(cmds) != 1 || cmds[0] != "appmsg "+id+" -create" {
		t.Errorf("the gateway received the commands %q", cmds)
	}
	if appmsg.SchemaId != schemaLayoutId() {
		t.Errorf("Appmsg of %s, want %s", lib_x2prot.SchemaIdText(appmsg.SchemaId), id)
	}
}

// Have the gateway refuse the store's open of /sys/schema, and check that the
// store registers its layout without publishing, and that the app sees no
// part of the refused open:
//  1. Make the gateway refuse /sys/schema, and run the loop with a store of
//     schemaLayout in the handler.
//  2. Wait for the app to hear Appmsg of the layout.
//  3. Check that the gateway received appmsg <id> -create, and no record and
//     no sync.
//  4. Check that the app saw no GwError and no OpenEnd before Appmsg.
func TestLayoutStoreRefused(t *testing.T) {
	gw := fakegw.New(t)
	gw.Refuse["/sys/schema"] = true
	evc, _ := runStore(t, gw)
	appmsg, seen := awaitAppmsg(t, evc)
	checkRegistered(t, gw, appmsg)
	if n, m := gw.Count(x2gen.Seqmsg_Type), gw.Count(x2gen.UGSyncMsg_Type); n != 0 || m != 0 {
		t.Errorf("the store sent %d records and %d syncs", n, m)
	}
	for _, ev := range seen {
		switch ev.(type) {
		case GwError, OpenEnd:
			t.Errorf("the app saw %T of the store's open", ev)
		}
	}
}

// Have the store publish its layout and wait for the commit, and check that it
// fetches its last record at the cluster's acklevel and registers on the end
// of that fetch:
//  1. Make the gateway promise acklevel 2 and hold every fetch, and run the
//     loop with a store of schemaLayout in the handler.
//  2. Wait for the gateway to receive a fetch.
//  3. Check that the fetch reads [0, 1) of /sys/schema at acklevel 2 under the
//     request id value storeOpen+1, and that the gateway received no command
//     while it held the fetch.
//  4. Let the fetch go, and wait for the app to hear Appmsg of the layout.
//  5. Check that the gateway received appmsg <id> -create, and that the app saw
//     no record and no end of the store's fetch.
func TestLayoutStoreFetch(t *testing.T) {
	gw := fakegw.New(t)
	gw.Acklevel = 2
	gw.HoldFetches(true)
	evc, _ := runStore(t, gw)
	awaitTrue(t, "the store's fetch", func() bool { return len(gw.Fetches()) == 1 })
	time.Sleep(50 * time.Millisecond)
	f := gw.Fetches()[0]
	if f.BegSeq != 0 || f.EndSeq != 1 || f.Flags.Acklevel() != 2 || f.RequestId.Value != storeOpen+1 {
		t.Errorf("the store fetched [%d, %d) at acklevel %d under %d", f.BegSeq, f.EndSeq, f.Flags.Acklevel(), f.RequestId.Value)
	}
	if cmds := gw.Cmds(); len(cmds) != 0 {
		t.Errorf("the store sent %q before its fetch ended", cmds)
	}
	gw.HoldFetches(false)
	appmsg, seen := awaitAppmsg(t, evc)
	checkRegistered(t, gw, appmsg)
	for _, ev := range seen {
		switch ev.(type) {
		case Records, FetchEnd:
			t.Errorf("the app saw %T of the store's fetch", ev)
		}
	}
}

// Send eof reports while the store waits for the commit, and check that each
// reaches the app untouched and registers nothing:
//  1. Make the gateway hold every fetch, and run the loop with a store of
//     schemaLayout in the handler.
//  2. Wait for the gateway to receive the store's sync.
//  3. Send an eof report of /sys/schema under the request id value
//     storeOpen+1, and one under the value 7, each with eof_level 1.
//  4. Check that the app sees both reports as GwMsg, in order, under their ids.
//  5. Check that the gateway received no command.
//  6. Let the fetch go, and check that the app hears Appmsg of the layout.
func TestLayoutStoreEofReport(t *testing.T) {
	gw := fakegw.New(t)
	gw.HoldFetches(true)
	evc, do := runStore(t, gw)
	awaitTrue(t, "the store's sync", func() bool { return gw.Count(x2gen.UGSyncMsg_Type) == 1 })
	var ids []x2gen.RequestId
	do(func(c *Client) { ids = []x2gen.RequestId{c.RequestId(storeOpen + 1), c.RequestId(7)} })
	for _, id := range ids {
		gw.Send(&x2gen.GUEofMsg{RequestId: id, Acklevel: 1, Eof: algo.SeqType{Value: 1}, EofLevel: algo.SeqType{Value: 1}})
	}
	for k := 0; k < len(ids); {
		select {
		case ev := <-evc:
			if g, ok := ev.(GwMsg); ok {
				var m x2gen.GUEofMsg
				if err := m.Decode(g.Msg); err != nil || m.RequestId != ids[k] || m.EofLevel.Value != 1 {
					t.Errorf("report %d reached the app as %+v (%v)", k, m, err)
				}
				k++
			}
		case <-time.After(5 * time.Second):
			t.Fatalf("the app heard %d of the %d eof reports", k, len(ids))
		}
	}
	if cmds := gw.Cmds(); len(cmds) != 0 {
		t.Errorf("an eof report registered: the gateway received %q", cmds)
	}
	gw.HoldFetches(false)
	appmsg, _ := awaitAppmsg(t, evc)
	checkRegistered(t, gw, appmsg)
}

// Have the gateway end the store's fetch with retcode 1, and check that the
// store registers nothing until a reopen fetches again:
//  1. Make the gateway end a fetch with retcode 1 after its first record, and
//     run the loop with a store of schemaLayout in the handler.
//  2. Wait for the gateway to receive the store's fetch.
//  3. Check that the gateway received no command.
//  4. Cut the connection, and wait for the app to hear Appmsg of the layout.
//  5. Check that the gateway received a second fetch, and appmsg <id> -create.
func TestLayoutStoreFetchFailed(t *testing.T) {
	gw := fakegw.New(t)
	gw.FailAfter = 1
	evc, _ := runStore(t, gw)
	awaitTrue(t, "the store's fetch", func() bool { return len(gw.Fetches()) == 1 })
	time.Sleep(100 * time.Millisecond)
	if cmds := gw.Cmds(); len(cmds) != 0 {
		t.Fatalf("a failed fetch registered: the gateway received %q", cmds)
	}
	gw.Cut()
	appmsg, _ := awaitAppmsg(t, evc)
	if n := len(gw.Fetches()); n != 2 {
		t.Errorf("the gateway received %d fetches", n)
	}
	checkRegistered(t, gw, appmsg)
}
