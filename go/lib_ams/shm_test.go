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
// Target: golib_ams (custom) -- The Go port of lib_ams: the ring pair of a native-api userproc
// Source: go/lib_ams/shm_test.go
//
// How lib_ams reads the -proc: argument of a native-api userproc.

package lib_ams

import (
	"encoding/binary"
	"os"
	"path/filepath"
	"runtime"
	"sort"
	"sync/atomic"
	"testing"
	"time"

	"algox2/go/gen/ams"
)

// The key form x2sup appends parses to the id, the two ring files, the FIFOs
// that wake their peers and the FIFOs this process parks on, and a value lib_ams would refuse is refused here too.
func TestParseProcSpecReadsTheKeyForm(t *testing.T) {
	spec, err := ParseProcSpec("id:dev1.user-0-2,prefix:x2-7,in:a,out:b,nick:rd")
	if err != nil {
		t.Fatal(err)
	}
	shmdir := "/dev/shm/"
	if runtime.GOOS == "darwin" {
		shmdir = "/Volumes/shm/"
	}
	if spec.ProcId.Procidx() != 2 || spec.InPath != shmdir+"x2-7-a.ams" || spec.OutPath != shmdir+"x2-7-b.ams" ||
		spec.InWake != shmdir+"x2-7.wake/a.w" || spec.OutWake != shmdir+"x2-7.wake/b." ||
		spec.InPark != shmdir+"x2-7.wake/a." || spec.OutPark != shmdir+"x2-7.wake/b.w" {
		t.Fatalf("parsed %+v", spec)
	}
	if _, err := ParseProcSpec("user-0-2,prefix:x2-7,in:a,out:b"); err != nil {
		t.Fatal(err)
	}
	for _, bad := range []string{
		"user-0-2,user-0-3,in:a,out:b",
		"id:user-0-2,in:a",
		"id:user-0-2,gw:127.0.0.1:1",
		"id:user-0-2,in:a,out:b,shadow:Y",
		"id:user-0-2,in:a,out:b,color:red",
		"id:x2gw-0-0,in:a,out:b",
	} {
		if _, err := ParseProcSpec(bad); err == nil {
			t.Errorf("%s parses", bad)
		}
	}
}

// Read proc ids of two process types, and check that each parses only under
// its own type.
func TestParseProcIdTakesItsType(t *testing.T) {
	id, ok := ParseProcId("dev1.x2bench-3-4", ams.Proctype_x2bench)
	if !ok || id.Proctype() != ams.Proctype_x2bench || id.Nodeidx() != 3 || id.Procidx() != 4 {
		t.Fatalf("parsed %v %v", id, ok)
	}
	if _, ok := ParseProcId("x2bench-3-4", ams.Proctype_user); ok {
		t.Fatal("an x2bench id parses as a user")
	}
}

// makeRing writes the file of a signaled ring at PATH with one reader slot,
// held by this process, and returns it mapped.
func makeRing(t *testing.T, path string) *ring {
	t.Helper()
	const mask, maxmsg, datastart = 65535, 1024, 4096
	buf := make([]byte, datastart+mask+1+maxmsg)
	put := func(off int, value uint32) {
		binary.LittleEndian.PutUint32(buf[off:], value)
	}
	var hdr ams.Shmhdr
	hdr.Init()
	put(ams.Shmhdr_Off_magic, hdr.Magic)
	put(ams.Shmhdr_Off_max_msg_size, maxmsg)
	put(ams.Shmhdr_Off_offset_mask, mask)
	put(ams.Shmhdr_Off_n_shmember, 1)
	put(ams.Shmhdr_Off_max_shmember, 2)
	put(ams.Shmhdr_Off_datastart, datastart)
	put(ams.Shmhdr_Off_writer_pid, uint32(os.Getpid()))
	put(memberAt(0)+ams.Shmember_Off_pid, uint32(os.Getpid()))
	buf[ams.Shmhdr_Off_signaled] = 1
	if err := os.WriteFile(path, buf, 0600); err != nil {
		t.Fatal(err)
	}
	r, err := openRing(path)
	if err != nil {
		t.Fatal(err)
	}
	t.Cleanup(r.close)
	return r
}

// publish writes one message of N bytes on R, as its writer.
func publish(r *ring, n int) {
	woff := r.u64(ams.Shmhdr_Off_woff)
	binary.LittleEndian.PutUint32(r.msg(woff)[4:], uint32(n))
	r.setU64(ams.Shmhdr_Off_woff, addOffset(woff, n))
}

// untilRaised waits for the u32 at OFF of R to read 1, as a peer does before
// it decides to wake.
func untilRaised(t *testing.T, r *ring, off int) {
	t.Helper()
	start := time.Now()
	for r.u32(off) == 0 {
		if time.Since(start) > 5*time.Second {
			t.Fatal("never parked")
		}
		runtime.Gosched()
	}
}

// testPair returns a pair over a signaled in ring and out ring in a directory
// of its own, with its FIFOs in x.wake there, and a second mapping of each
// ring for the test to act as the gateway through.
func testPair(t *testing.T) (*ShmPair, *ring, *ring) {
	dir := t.TempDir()
	in := makeRing(t, filepath.Join(dir, "in.ams"))
	out := makeRing(t, filepath.Join(dir, "out.ams"))
	p := &ShmPair{
		rx:           &reader{ring: in, wakePath: filepath.Join(dir, "x.wake/in.w"), wake: -1, parkPath: filepath.Join(dir, "x.wake/in.0")},
		tx:           out,
		txWakePrefix: filepath.Join(dir, "x.wake/out."),
		txParkPath:   filepath.Join(dir, "x.wake/out.w"),
	}
	gwIn, err := openRing(filepath.Join(dir, "in.ams"))
	if err != nil {
		t.Fatal(err)
	}
	t.Cleanup(gwIn.close)
	gwOut, err := openRing(filepath.Join(dir, "out.ams"))
	if err != nil {
		t.Fatal(err)
	}
	t.Cleanup(gwOut.close)
	return p, gwIn, gwOut
}

// Park a read on an empty ring, and check that the gateway's byte wakes it
// long before its wait would end:
//  1. Start a read on an empty signaled ring.
//  2. Wait for the slot's sleeping flag, then 20ms more.
//  3. Publish a message, see the flag still up, and write the slot's FIFO.
//  4. Check that the read returns the message in under half of parkWait after
//     the byte, with the flag down, and that the wake directory has mode 0700.
//
// A park that missed the byte would end at its own timeout, about 80ms after
// the byte, and find the message then.
func TestParkedReadWakesOnTheWritersByte(t *testing.T) {
	p, gw, _ := testPair(t)
	type result struct {
		n  int
		at time.Time
	}
	done := make(chan result, 1)
	go func() {
		n, _ := p.Read(make([]byte, 256))
		done <- result{n, time.Now()}
	}()
	sleeping := memberAt(0) + ams.Shmember_Off_sleeping
	untilRaised(t, gw, sleeping)
	time.Sleep(20 * time.Millisecond)
	publish(gw, 64)
	if gw.u32(sleeping) != 1 {
		t.Fatal("the flag came down before the wakeup")
	}
	fd := -1
	woke := time.Now()
	if !wake(&fd, p.rx.parkPath) {
		t.Fatal("the reader made no FIFO")
	}
	got := <-done
	if took := got.at.Sub(woke); got.n != 64 || took >= parkWait/2 {
		t.Fatalf("read %d bytes, %v after the byte", got.n, took)
	}
	if gw.u32(sleeping) != 0 {
		t.Fatal("the flag stayed up")
	}
	if info, err := os.Stat(filepath.Dir(p.rx.parkPath)); err != nil || info.Mode().Perm() != 0700 {
		t.Fatalf("wake directory %v %v", info, err)
	}
}

// Publish a message, then park the reader, and check that it finds the
// message and returns at once with its flag down.
func TestReaderWithAMessageWaitingDoesNotPark(t *testing.T) {
	p, gw, _ := testPair(t)
	publish(gw, 64)
	start := time.Now()
	if p.parkReader() {
		t.Fatal("the reader parked over a message")
	}
	if took := time.Since(start); took > parkWait/2 {
		t.Fatalf("took %v", took)
	}
	if gw.u32(memberAt(0)+ams.Shmember_Off_sleeping) != 0 {
		t.Fatal("the flag stayed up")
	}
}

// Park a write on a full ring, and check that a reader that frees room wakes
// it long before its wait would end:
//  1. Fill the out ring to its write limit, and start a write of one frame.
//  2. Wait for writer_sleeping, then 20ms more.
//  3. Move the reader's slot to the write offset, take the flag down, and write
//     the writer's FIFO, as the gateway's drain does.
//  4. Check that the write returns in under half of parkWait after the byte,
//     and published the frame.
func TestParkedWriteWakesWhenAReaderFreesRoom(t *testing.T) {
	p, _, gw := testPair(t)
	full := gw.writeLimit()
	gw.setU64(ams.Shmhdr_Off_woff, full)
	frame := make([]byte, 64)
	binary.LittleEndian.PutUint32(frame[4:], 64)
	done := make(chan time.Time, 1)
	go func() {
		if err := p.Write(frame); err != nil {
			t.Error(err)
		}
		done <- time.Now()
	}()
	untilRaised(t, gw, ams.Shmhdr_Off_writer_sleeping)
	time.Sleep(20 * time.Millisecond)
	gw.setU64(memberAt(0)+ams.Shmember_Off_offset, full)
	gw.setU32(ams.Shmhdr_Off_writer_sleeping, 0)
	fd := -1
	woke := time.Now()
	if !wake(&fd, p.txParkPath) {
		t.Fatal("the writer made no FIFO")
	}
	if took := (<-done).Sub(woke); took >= parkWait/2 {
		t.Fatalf("returned %v after the byte", took)
	}
	if gw.u64(ams.Shmhdr_Off_woff) != addOffset(full, 64) {
		t.Fatal("the frame is not on the ring")
	}
}

// Park a read on an empty ring, close the pair as soon as the read's flag is
// up, and check that the read returns end of file in under half of parkWait.
// A close that wrote no byte would leave the read parked until its wait ends,
// a full parkWait later.
func TestCloseEndsAParkedRead(t *testing.T) {
	p, gw, _ := testPair(t)
	var n atomic.Int64
	n.Store(-1)
	done := make(chan struct{})
	go func() {
		got, _ := p.Read(make([]byte, 64))
		n.Store(int64(got))
		close(done)
	}()
	untilRaised(t, gw, memberAt(0)+ams.Shmember_Off_sleeping)
	closed := time.Now()
	p.Close()
	select {
	case <-done:
	case <-time.After(5 * time.Second):
		t.Fatal("the read never returned")
	}
	if took := time.Since(closed); n.Load() != 0 || took >= parkWait/2 {
		t.Fatalf("read %d bytes, %v after the close", n.Load(), took)
	}
}

// Read an unsignaled ring while the gateway publishes one message at a time,
// and check that the reads return at once and that the reader never parks:
//  1. Clear the in ring's signaled byte, and start a reader.
//  2. For each of 21 messages, spin 3ms with the ring empty, then publish it
//     and spin until the reader has it.
//  3. Repeat step 2 until the median read took under 50us, at most 5 times.
//  4. Check that one try met the bound, and that the reader made no wake
//     directory.
//
// A reader that slept between looks reads each message only when the runtime
// fires its timer, which it does late, and with the old backoff of 20us
// doubling to 1ms the median is near 200us on every try.  A busy host can
// spoil a try of a spinning reader, and a later try then meets the bound.  The
// test spins where it waits, because a goroutine that blocks runs the timers
// that are due and wakes a sleeping reader early, as the gateway, in another
// process, never does.
func TestUnsignaledReadSpins(t *testing.T) {
	if runtime.GOMAXPROCS(0) < 2 {
		t.Skip("the reader and this goroutine both spin, so each needs a P")
	}
	p, gw, _ := testPair(t)
	gw.m[ams.Shmhdr_Off_signaled] = 0
	const rounds, tries, bound = 21, 5, 50 * time.Microsecond
	var nread, readAt atomic.Int64
	done := make(chan struct{})
	go func() {
		defer close(done)
		buf := make([]byte, 256)
		for {
			n, _ := p.Read(buf)
			if n == 0 {
				return
			}
			readAt.Store(time.Now().UnixNano())
			nread.Add(1)
		}
	}()
	defer func() {
		p.Close()
		<-done
	}()
	best := time.Hour
	for try := 0; try < tries && best >= bound; try++ {
		took := make([]time.Duration, rounds)
		for i := range took {
			for start := time.Now(); time.Since(start) < 3*time.Millisecond; {
			}
			want := nread.Load() + 1
			start := time.Now()
			publish(gw, 64)
			for nread.Load() < want {
				if time.Since(start) > 5*time.Second {
					t.Fatal("the read never returned")
				}
			}
			took[i] = time.Duration(readAt.Load() - start.UnixNano())
		}
		sort.Slice(took, func(i, j int) bool { return took[i] < took[j] })
		best = min(best, took[rounds/2])
	}
	if best >= bound {
		t.Fatalf("the median read took %v on the best of %d tries", best, tries)
	}
	if _, err := os.Stat(filepath.Dir(p.rx.parkPath)); !os.IsNotExist(err) {
		t.Fatalf("the reader parked: %v", err)
	}
}
