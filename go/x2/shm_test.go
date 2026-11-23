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
// Source: go/x2/shm_test.go
//

// What a connection over a shm ring pair leaves behind.

package x2

import (
	"encoding/binary"
	"os"
	"path/filepath"
	"runtime"
	"strconv"
	"strings"
	"testing"
	"time"

	"algox2/go/gen/ams"
	"algox2/go/lib_ams"
)

// makeRing writes a ring file at PATH whose one member slot is the reader slot
// of PROC, which is what lib_ams.OpenShmPair looks for.
func makeRing(t *testing.T, path string, proc ams.ProcId) {
	t.Helper()
	const ctrl = 4096
	buf := make([]byte, ctrl+(1<<20)+(1<<16))
	put := func(off int, value uint32) {
		binary.LittleEndian.PutUint32(buf[off:], value)
	}
	var hdr ams.Shmhdr
	hdr.Init()
	put(ams.Shmhdr_Off_magic, hdr.Magic)
	put(ams.Shmhdr_Off_max_msg_size, 1<<16)
	put(ams.Shmhdr_Off_offset_mask, (1<<20)-1)
	put(ams.Shmhdr_Off_datastart, ctrl)
	put(ams.Shmhdr_Off_n_shmember, 1)
	put(ams.Shmhdr_Off_max_shmember, 1)
	var id ams.GrpmemberId
	id.Init()
	id.ProcId = proc
	id.Flags.SetR(true)
	id.Encode(buf[ams.Shmhdr_Sizeof+ams.Shmember_Off_grpmember_id:])
	if err := os.WriteFile(path, buf, 0600); err != nil {
		t.Fatal(err)
	}
}

// mapped returns the mappings this process holds of files under DIR, and the
// address space they take.  It reads /proc/self/maps, so a host without /proc,
// macOS among them, skips the calling test.  The unmap it checks runs the same
// code on every platform, and the Linux runs cover it.
func mapped(t *testing.T, dir string) (int, uint64) {
	t.Helper()
	text, err := os.ReadFile("/proc/self/maps")
	if os.IsNotExist(err) {
		t.Skip("no /proc/self/maps to count mappings in")
	}
	if err != nil {
		t.Fatal(err)
	}
	count := 0
	var size uint64
	for _, line := range strings.Split(string(text), "\n") {
		if !strings.Contains(line, dir) {
			continue
		}
		count++
		bound := strings.Split(strings.Fields(line)[0], "-")
		lo, _ := strconv.ParseUint(bound[0], 16, 64)
		hi, _ := strconv.ParseUint(bound[1], 16, 64)
		size += hi - lo
	}
	return count, size
}

// makeRingPair writes the in and out rings of user-0-1 under DIR and returns
// their prefix, as Options.Proc names it.
func makeRingPair(t *testing.T, dir string) string {
	t.Helper()
	prefix := filepath.Join(dir, "fixture")
	id, ok := lib_ams.ParseProcId("user-0-1", ams.Proctype_user)
	if !ok {
		t.Fatal("user-0-1 is a proc id")
	}
	makeRing(t, prefix+"-input.ams", id)
	makeRing(t, prefix+"-output.ams", id)
	return prefix
}

// readWoff returns the write offset of the ring file at PATH: the bytes its
// writer has put in it since the ring was made.
func readWoff(t *testing.T, path string) uint64 {
	t.Helper()
	buf, err := os.ReadFile(path)
	if err != nil {
		t.Fatal(err)
	}
	return binary.LittleEndian.Uint64(buf[ams.Shmhdr_Off_woff:])
}

// runLeave runs a client on the rings under PREFIX, leaves once STOP closes,
// and fails the test unless the run ends with no error within ten seconds.
func runLeave(t *testing.T, prefix string, stop chan struct{}, started func()) {
	t.Helper()
	done := make(chan error, 1)
	leave := Chan(stop, func(*Client, struct{}) {}, func(c *Client) { c.Leave() })
	go func() {
		done <- Run(Options{Proc: "id:user-0-1,prefix:" + prefix + ",in:input,out:output"}, func(*Client, Event) {}, leave)
	}()
	started()
	select {
	case err := <-done:
		if err != nil {
			t.Fatal(err)
		}
	case <-time.After(10 * time.Second):
		t.Fatal("the run did not end")
	}
}

// Run a client on a shm pair whose login goes unanswered, and leave, ten
// times, and check that the client gives back both mappings each time:
//  1. Write two rings whose one reader slot is this process's.
//  2. Start Run on them, wait until the client has written its login into the
//     out ring, and leave from a Chan input that closes.
//  3. Check that each run ends with no error.
//  4. Check that /proc/self/maps holds no mapping of the rings.
//
// A mapping kept here outlives every attempt: no close, no collection and no
// unlink gives one back.
func TestLeaveReleasesShmAfterUnansweredLogin(t *testing.T) {
	dir := t.TempDir()
	prefix := makeRingPair(t, dir)
	out := prefix + "-output.ams"
	for i := 0; i < 10; i++ {
		stop := make(chan struct{})
		woff := readWoff(t, out)
		runLeave(t, prefix, stop, func() {
			deadline := time.Now().Add(10 * time.Second)
			for readWoff(t, out) == woff {
				if time.Now().After(deadline) {
					t.Fatal("the client wrote no login into the out ring")
				}
				time.Sleep(time.Millisecond)
			}
			close(stop)
		})
	}
	runtime.GC()
	if n, size := mapped(t, dir); n != 0 {
		t.Fatalf("ten runs left %d mappings, %d bytes", n, size)
	}
}

// Leave before the dial of a shm pair answers, two hundred times, and check
// that every dial's rings are given back:
//  1. Write two rings whose one reader slot is this process's.
//  2. Start Run on them with a Chan input that is closed already, so the client
//     leaves while its dial may still be under way.
//  3. Check that each run ends with no error.
//  4. Check that /proc/self/maps holds no mapping of the rings.
//
// A dial that answers after the loop ended carries a ring pair that holds the
// writer lock of the out ring, and the next client on the rings fails its dial
// with EAGAIN while that pair stays open.
func TestLeaveReleasesShmOfLateDial(t *testing.T) {
	dir := t.TempDir()
	prefix := makeRingPair(t, dir)
	for i := 0; i < 200; i++ {
		stop := make(chan struct{})
		close(stop)
		runLeave(t, prefix, stop, func() {})
	}
	runtime.GC()
	if n, size := mapped(t, dir); n != 0 {
		t.Fatalf("two hundred runs left %d mappings, %d bytes", n, size)
	}
}
