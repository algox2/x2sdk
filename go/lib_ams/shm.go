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
// Source: go/lib_ams/shm.go
//

// The shared-memory pair a native-api userproc speaks to its gateway over.
//
// x2sup launches the child with `-proc:id:<procid>,prefix:<prefix>,in:<grp>,out:<grp>`
// after creating two lib_ams rings in the segment directory and registering the child on
// them: the child reads the in ring, which its gateway writes, and writes the
// out ring, which its gateway reads.  The frames on the rings are the client
// protocol's frames, the same bytes a TCP connection carries, one frame per ring
// message, so everything above the transport is shared with TCP.
//
// A ring file is a control area and a body.  The control area opens with the
// header (ams.Shmhdr), followed by max_shmember reader slots (ams.Shmember) and
// then the ring's channels.  amc generates the layout of each from the schema,
// the same layout C++ is held to.  Messages sit in the body at datastart + (offset & mask), each
// beginning with its u32 type and u32 length, and offsets advance to the next
// multiple of 64.  A message never wraps: the body is followed by one maximum
// message of overflow room.  The writer publishes a message by raising the
// header's write offset; a reader consumes it by raising its slot's offset.
//
// This side speaks both halves of lib_ams's signaled mode.  After a write it
// wakes every reader that parked on the ring, and after a read it wakes a writer
// that parked for want of room once half the ring has drained.  A wakeup is one
// byte written to the FIFO of the parked endpoint, which lib_ams keeps in the
// instance's wake directory beside the rings: <prefix>.wake/<grp>.w for a
// ring's writer and <prefix>.wake/<grp>.<slot> for a reader slot.
//
// And it parks the same way.  A ring whose header says signaled was made by a
// process that sleeps between events, and its peers wake whoever parked on it.
// On such a ring this side, finding no message to read or no room to write,
// raises its sleeping flag, looks at the ring again, and then waits on its
// endpoint's FIFO.  The handshake is Dekker-shaped -- store my flag, load the
// peer's offset, while the peer stores its offset and loads my flag -- and
// without a full fence between the store and the load both sides can miss and
// the wakeup is lost.  Go's atomics are sequentially consistent, which gives
// that fence.  A ring that is not signaled has a peer that never wakes anyone,
// since it polls; there this side polls too, and spins as a lib_ams process in
// poll mode does.  It never sleeps between looks: the runtime rounds a sleep
// shorter than a millisecond up to one, so a backoff of microseconds would make
// a reader a millisecond late.

package lib_ams

import (
	"encoding/binary"
	"errors"
	"fmt"
	"os"
	"path/filepath"
	"runtime"
	"strconv"
	"strings"
	"sync/atomic"
	"syscall"
	"time"
	"unsafe"

	"algox2/go/gen/ams"
)

// ring is one lib_ams ring mapped into this process.
type ring struct {
	file      *os.File
	m         []byte
	mask      uint64
	maxmsg    int
	datastart int
}

// openRing maps the ring file at PATH and returns it, refused when the file is
// not a lib_ams ring or its geometry does not fit the file.
func openRing(path string) (*ring, error) {
	file, err := os.OpenFile(path, os.O_RDWR, 0)
	if err != nil {
		return nil, err
	}
	info, err := file.Stat()
	if err != nil {
		file.Close()
		return nil, err
	}
	n := int(info.Size())
	if n < ams.Shmhdr_Sizeof {
		file.Close()
		return nil, fmt.Errorf("x2: %s: too short for a ring", path)
	}
	m, err := syscall.Mmap(int(file.Fd()), 0, n, syscall.PROT_READ|syscall.PROT_WRITE, syscall.MAP_SHARED)
	if err != nil {
		file.Close()
		return nil, err
	}
	r := &ring{file: file, m: m}
	var hdr ams.Shmhdr
	hdr.Init()
	if r.u32(ams.Shmhdr_Off_magic) != hdr.Magic {
		r.close()
		return nil, fmt.Errorf("x2: %s: bad ring magic", path)
	}
	r.mask = uint64(r.u32(ams.Shmhdr_Off_offset_mask))
	r.maxmsg = int(r.u32(ams.Shmhdr_Off_max_msg_size))
	r.datastart = int(r.u32(ams.Shmhdr_Off_datastart))
	if r.datastart+int(r.mask)+1+r.maxmsg > n {
		r.close()
		return nil, fmt.Errorf("x2: %s: ring geometry exceeds the file", path)
	}
	return r, nil
}

// close unmaps the ring and closes its file.
func (r *ring) close() {
	if r.m != nil {
		syscall.Munmap(r.m)
		r.m = nil
	}
	r.file.Close()
}

// u32 returns the u32 at byte OFF of the mapping, read atomically.
func (r *ring) u32(off int) uint32 {
	return atomic.LoadUint32((*uint32)(unsafe.Pointer(&r.m[off])))
}

// setU32 stores X as the u32 at byte OFF of the mapping.
func (r *ring) setU32(off int, x uint32) {
	atomic.StoreUint32((*uint32)(unsafe.Pointer(&r.m[off])), x)
}

// u64 returns the u64 at byte OFF of the mapping, read atomically.
func (r *ring) u64(off int) uint64 {
	return atomic.LoadUint64((*uint64)(unsafe.Pointer(&r.m[off])))
}

// setU64 stores X as the u64 at byte OFF of the mapping.
func (r *ring) setU64(off int, x uint64) {
	atomic.StoreUint64((*uint64)(unsafe.Pointer(&r.m[off])), x)
}

// memberAt returns the byte offset of reader slot I.
func memberAt(i int) int {
	return ams.Shmhdr_Sizeof + ams.Shmember_Sizeof*i
}

// nmember returns the number of reader slots in use, never more than the control
// area holds.
func (r *ring) nmember() int {
	return int(min(r.u32(ams.Shmhdr_Off_n_shmember), r.u32(ams.Shmhdr_Off_max_shmember)))
}

// msg returns the bytes of the message at ring offset OFF, up to the end of the
// overflow room, so a message never wraps.
func (r *ring) msg(off uint64) []byte {
	return r.m[r.datastart+int(off&r.mask):]
}

// addOffset returns OFF advanced past a message of N bytes, to the next multiple
// of 64.
func addOffset(off uint64, n int) uint64 {
	return (off + uint64(n) + 63) & ^uint64(63)
}

// signaled reports whether the ring's writer runs in signaled mode, so that its
// endpoints park and their peers wake them.  The creator sets the flag once.
func (r *ring) signaled() bool {
	return r.m[ams.Shmhdr_Off_signaled] != 0
}

// eof returns true when the ring's writer marked it finished.  It loads the
// aligned word holding the flag atomically, so the load stays ordered against
// the woff load of the drain that follows it.
func (r *ring) eof() bool {
	word := ams.Shmhdr_Off_eof &^ 3
	return (r.u32(word)>>(8*(ams.Shmhdr_Off_eof-word)))&0xff != 0
}

// writeLimit returns the write offset below which the writer has room for one
// more message: the slowest reader's offset plus the body, less two maximum
// messages.
func (r *ring) writeLimit() uint64 {
	slowest := uint64(0)
	for i := 0; i < r.nmember(); i++ {
		off := r.u64(memberAt(i) + ams.Shmember_Off_offset)
		if i == 0 || off < slowest {
			slowest = off
		}
	}
	return slowest + r.mask + 1 - 2*uint64(r.maxmsg)
}

// hasMsg reports whether the ring holds a whole message for the reader at
// offset ROFF.
func (r *ring) hasMsg(roff uint64) bool {
	woff := r.u64(ams.Shmhdr_Off_woff)
	if roff+8 > woff {
		return false
	}
	n := uint64(binary.LittleEndian.Uint32(r.msg(roff)[4:]))
	return n >= 8 && n <= uint64(r.maxmsg) && roff+n <= woff
}

// parkWait is how long a park waits on its FIFO before the endpoint looks at
// the ring again, so a wakeup that went astray costs it this long at most.
const parkWait = 100 * time.Millisecond

// reader is the read side: the ring, this process's slot on it, the bytes of
// the message at that slot already copied out, the FIFO that wakes the ring's
// writer with its descriptor, -1 until the first wakeup opens it, and the
// FIFO this reader parks on when the ring is signaled.
type reader struct {
	ring     *ring
	slot     int
	part     int
	wakePath string
	wake     int
	parkPath string
}

// ShmPair is a native-api userproc's pair of rings to its gateway.  txWake
// holds the descriptor of each reader slot's FIFO on the out ring, -1 until the
// first wakeup of the slot opens it, and the slot's number completes
// txWakePrefix into the FIFO's path.  The link's reader goroutine alone reads
// the pair, and its writer goroutine alone writes it, so the two sides need no
// lock.  txParkPath is the FIFO the out ring's writer parks on.  rxPark and
// txPark hold the FIFOs this process parks on as the in ring's reader and as
// the out ring's writer, each opened at the first park that can open it.
// closed, rxPark and txPark are the fields both goroutines and the loop touch:
// a close wakes a read or a write parked on its FIFO.
type ShmPair struct {
	rx           *reader
	tx           *ring
	txWakePrefix string
	txWake       []int
	txParkPath   string
	rxPark       atomic.Pointer[os.File]
	txPark       atomic.Pointer[os.File]
	closed       atomic.Bool
	procId       ams.ProcId
}

// ProcSpec is what a -proc: argument names.
type ProcSpec struct {
	ProcId  ams.ProcId // the process id x2sup assigned
	InPath  string     // the ring the gateway writes and this process reads
	OutPath string     // the ring this process writes and the gateway reads
	InWake  string     // the FIFO that wakes the in ring's writer
	OutWake string     // a reader slot's number completes it into the FIFO that wakes that reader
	InPark  string     // this process's slot number completes it into the FIFO it parks on as the in ring's reader
	OutPark string     // the FIFO this process parks on as the out ring's writer
}

// ParseProcId returns the proc id TEXT names, [<cluster>.]<proctype>-<node>-<index>,
// when its process type is PROCTYPE, and false when TEXT is not one.  The codecs
// print a process type and read none, so the caller names the one it expects: a
// userproc's -proc: names a user, and an x2bench worker's name an x2bench.
func ParseProcId(text string, proctype uint8) (ams.ProcId, bool) {
	var ret ams.ProcId
	ret.Init()
	text = text[strings.LastIndex(text, ".")+1:]
	field := strings.Split(text, "-")
	if len(field) < 3 || field[len(field)-3] != ams.Proctype_Print(proctype) {
		return ret, false
	}
	node, err := strconv.ParseUint(field[len(field)-2], 10, 16)
	if err != nil {
		return ret, false
	}
	index, err := strconv.ParseUint(field[len(field)-1], 10, 16)
	if err != nil {
		return ret, false
	}
	ret.SetProctype(proctype)
	ret.SetNodeidx(uint16(node))
	ret.SetProcidx(uint16(index))
	return ret, true
}

// shmPath returns NAME's path in the segment directory, /dev/shm on Linux and
// the RAM disk /Volumes/shm on macOS, or NAME itself when it is already a path.
func shmPath(name string) string {
	if strings.HasPrefix(name, "/") {
		return name
	}
	shmdir := "/dev/shm/"
	if runtime.GOOS == "darwin" {
		shmdir = "/Volumes/shm/"
	}
	return shmdir + name
}

// ringPath returns the ring file lib_ams names for group GRP under PREFIX:
// <prefix>-<grp>.ams in the segment directory.
func ringPath(prefix, grp string) string {
	return shmPath(prefix + "-" + grp + ".ams")
}

// wakePath returns the FIFO that wakes the endpoint ROLE of the ring of group
// GRP under PREFIX: ROLE w is the ring's writer, and a slot number is that
// reader.
func wakePath(prefix, grp, role string) string {
	return shmPath(prefix + ".wake/" + grp + "." + role)
}

// ParseProcSpec returns the spec SPEC holds, the text after -proc:.  SPEC is a
// comma-separated list of key:value tokens -- id, prefix, in, out, nick, gw and
// shadow -- and a token without a colon is the id, as lib_ams reads it.  This
// client attaches over the shm pair alone, so the spec must name the id and both
// rings; nick and gw are accepted and unused.  It is refused when a key is
// unknown, the id is named twice, one ring is named without the other, no ring
// is named, or shadow is set, since this client keeps no checkpoint to shadow.
func ParseProcSpec(spec string) (ProcSpec, error) {
	var ret ProcSpec
	var id, prefix, inGrp, outGrp string
	hasId := false
	for _, token := range strings.Split(spec, ",") {
		key, value, named := strings.Cut(token, ":")
		if !named {
			key, value = "id", token
		}
		switch {
		case token == "":
		case key == "id" && hasId:
			return ret, fmt.Errorf("x2: -proc:%s: id named twice", spec)
		case key == "id":
			id, hasId = value, true
		case key == "prefix":
			prefix = value
		case key == "in":
			inGrp = value
		case key == "out":
			outGrp = value
		case key == "nick" || key == "gw":
		case key == "shadow" && (value == "N" || value == "false" || value == "0"):
		case key == "shadow":
			return ret, fmt.Errorf("x2: -proc:%s: shadow is not supported", spec)
		default:
			return ret, fmt.Errorf("x2: -proc:%s: unknown key %q", spec, key)
		}
	}
	if !hasId {
		return ret, fmt.Errorf("x2: -proc:%s: no proc id", spec)
	}
	procId, ok := ParseProcId(id, ams.Proctype_user)
	if !ok {
		return ret, fmt.Errorf("x2: -proc:%s: bad proc id %q", spec, id)
	}
	if inGrp == "" || outGrp == "" {
		return ret, fmt.Errorf("x2: -proc:%s: expected both rings, in and out", spec)
	}
	ret.ProcId = procId
	ret.InPath = ringPath(prefix, inGrp)
	ret.OutPath = ringPath(prefix, outGrp)
	ret.InWake = wakePath(prefix, inGrp, "w")
	ret.OutWake = wakePath(prefix, outGrp, "")
	ret.InPark = wakePath(prefix, inGrp, "")
	ret.OutPark = wakePath(prefix, outGrp, "w")
	return ret, nil
}

// ProcArg returns the text after -proc: in this process's command line, the
// argument x2sup appends when it launches a userproc, and the empty string when
// the process has none.
func ProcArg() string {
	for _, a := range os.Args {
		if text, ok := strings.CutPrefix(a, "-proc:"); ok {
			return text
		}
	}
	return ""
}

// Args returns this process's arguments with the -proc: one taken out.  x2sup
// appends it to the command line of a native-api userproc, in a shape the flag
// package reads as an unknown flag and exits over, so a tool parses this rather
// than os.Args and runs the same whether it was launched by x2sup or by hand:
//
//	flag.CommandLine.Parse(x2.Args())
func Args() []string {
	ret := make([]string, 0, len(os.Args))
	for _, a := range os.Args[1:] {
		if !strings.HasPrefix(a, "-proc:") {
			ret = append(ret, a)
		}
	}
	return ret
}

// hostPid returns this process's pid as the host sees it.  In a pid namespace of
// its own, as a userproc runs, /proc stays the host's procfs, which resolves
// /proc/self to that pid, and every pid a ring records is the host's.
func hostPid() int {
	ret := os.Getpid()
	if s, err := os.Readlink("/proc/self"); err == nil {
		if pid, err := strconv.Atoi(s); err == nil && pid > 0 {
			ret = pid
		}
	}
	return ret
}

// OpenShmPair opens the rings SPEC names: it takes this process's reader slot on
// the in ring and the writer lock on the out ring.
func OpenShmPair(spec ProcSpec) (*ShmPair, error) {
	pid := hostPid()
	rx, err := openRing(spec.InPath)
	if err != nil {
		return nil, err
	}
	slot := -1
	for i := 0; i < rx.nmember(); i++ {
		// the member id is a packed message, read through its codec
		var id ams.GrpmemberId
		if err := id.Decode(rx.m[memberAt(i)+ams.Shmember_Off_grpmember_id:]); err != nil {
			rx.close()
			return nil, err
		}
		if id.ProcId == spec.ProcId && id.Flags.R() {
			slot = i
			break
		}
	}
	if slot < 0 {
		rx.close()
		return nil, fmt.Errorf("x2: %s: no reader slot for this process", spec.InPath)
	}
	rx.setU32(memberAt(slot)+ams.Shmember_Off_pid, uint32(pid))
	tx, err := openRing(spec.OutPath)
	if err != nil {
		rx.close()
		return nil, err
	}
	if err := syscall.Flock(int(tx.file.Fd()), syscall.LOCK_EX|syscall.LOCK_NB); err != nil {
		rx.close()
		tx.close()
		return nil, err
	}
	tx.setU32(ams.Shmhdr_Off_writer_pid, uint32(pid))
	return &ShmPair{
		rx:           &reader{ring: rx, slot: slot, wakePath: spec.InWake, wake: -1, parkPath: spec.InPark + strconv.Itoa(slot)},
		tx:           tx,
		txWakePrefix: spec.OutWake,
		txParkPath:   spec.OutPark,
		procId:       spec.ProcId,
	}, nil
}

// Close marks the pair closed, so a read in progress returns end of file and a
// write waiting for room fails, and gives back the ring descriptors and the
// writer lock.  A read or a write parked on its FIFO is woken by a byte written
// there.  The mappings stay: a read on another goroutine may be walking one,
// and a mapping taken away under it faults rather than reports.  The FIFO
// descriptors stay for the same reason: a wakeup in progress on another
// goroutine writes through one, and a number closed under it could name
// another file by the time it writes.
func (p *ShmPair) Close() {
	p.closed.Store(true)
	for _, park := range []*os.File{p.rxPark.Load(), p.txPark.Load()} {
		if park != nil {
			poke(park)
		}
	}
	p.rx.ring.file.Close()
	p.tx.file.Close()
}

// DestroyUnstarted gives back both mappings along with the descriptors and the
// writer lock.  Call it only on a pair whose background goroutines never
// started, and after every call using it has returned: nothing then holds a
// mapping, so unmapping is safe where close has to leave it.
func (p *ShmPair) DestroyUnstarted() {
	p.closed.Store(true)
	p.rx.ring.close()
	p.tx.close()
	for _, fd := range append(p.txWake, p.rx.wake) {
		if fd >= 0 {
			syscall.Close(fd)
		}
	}
	for _, park := range []*os.File{p.rxPark.Load(), p.txPark.Load()} {
		if park != nil {
			park.Close()
		}
	}
}

// Read copies whole messages, and the head of one that does not fit, from the in
// ring into BUF, and returns the bytes copied.  It waits for a message as long
// as it takes.  Zero bytes are the end of file: the pair was closed, or the
// gateway marked the ring finished and drained.
func (p *ShmPair) Read(buf []byte) (int, error) {
	for {
		if copied := drainRing(p.rx, buf); copied > 0 {
			return copied, nil
		}
		if p.closed.Load() {
			return 0, nil
		}
		if p.rx.ring.eof() {
			// The drain loaded woff before this eof load, so a last message can land
			// between them: drain once more, and zero bytes are then the end of file.
			return drainRing(p.rx, buf), nil
		}
		if !p.rx.ring.signaled() || !p.parkReader() {
			runtime.Gosched()
		}
	}
}

// Write writes each frame of BUF, which holds whole frames, as one message on
// the out ring, waiting for room when the gateway lags, then wakes the readers
// that parked on the ring.  A close of the pair ends the wait for room.
func (p *ShmPair) Write(buf []byte) error {
	tx := p.tx
	for pos := 0; pos+8 <= len(buf); {
		n := int(binary.LittleEndian.Uint32(buf[pos+4:]))
		if n < 8 || pos+n > len(buf) {
			return errors.New("x2: partial frame")
		}
		if n > tx.maxmsg {
			return fmt.Errorf("x2: frame of %d bytes exceeds the ring", n)
		}
		for {
			if p.closed.Load() {
				return syscall.EPIPE
			}
			woff := tx.u64(ams.Shmhdr_Off_woff)
			if woff < tx.writeLimit() {
				copy(tx.msg(woff)[:n], buf[pos:pos+n])
				tx.setU64(ams.Shmhdr_Off_woff, addOffset(woff, n))
				break
			}
			// the reader that frees the room may be parked on what this write
			// already published, so its wakeup goes before the wait
			p.wakeReaders()
			if !tx.signaled() || !p.parkWriter() {
				runtime.Gosched()
			}
		}
		pos += n
	}
	p.wakeReaders()
	return nil
}

// drainRing copies what RD's ring holds for its slot into BUF and returns the
// bytes copied.  A message is consumed once all of it has been copied, so one
// longer than BUF comes out over several calls.  It wakes the ring's writer when
// the writer parked for room and half the ring is free again.
func drainRing(rd *reader, buf []byte) int {
	r := rd.ring
	slot := memberAt(rd.slot) + ams.Shmember_Off_offset
	copied := 0
	for copied < len(buf) {
		woff := r.u64(ams.Shmhdr_Off_woff)
		roff := r.u64(slot)
		if roff+8 > woff {
			break
		}
		msg := r.msg(roff)
		n := int(binary.LittleEndian.Uint32(msg[4:]))
		if n < 8 || roff+uint64(n) > woff {
			break
		}
		take := n - rd.part
		if room := len(buf) - copied; take > room {
			take = room
		}
		copy(buf[copied:copied+take], msg[rd.part:rd.part+take])
		copied += take
		rd.part += take
		if rd.part < n {
			break
		}
		rd.part = 0
		r.setU64(slot, addOffset(roff, n))
	}
	if copied > 0 && r.u32(ams.Shmhdr_Off_writer_sleeping) != 0 {
		if lag := r.u64(ams.Shmhdr_Off_woff) - r.u64(slot); lag <= (r.mask+1)/2 {
			r.setU32(ams.Shmhdr_Off_writer_sleeping, 0)
			// a wakeup that reached no FIFO leaves the writer parked, so its flag
			// goes back up and the next read that drains the ring tries again
			if pid := int(r.u32(ams.Shmhdr_Off_writer_pid)); pid > 0 && !wake(&rd.wake, rd.wakePath) {
				r.setU32(ams.Shmhdr_Off_writer_sleeping, 1)
			}
		}
	}
	return copied
}

// parkReader parks the in ring's reader on its slot's FIFO until the gateway
// wakes it, the pair closes, or parkWait passes, and reports true.  It reports
// false without waiting when a message raced in or the pair closed, and when
// the FIFO cannot be had or waited on, in which case the caller polls.  The
// slot's sleeping flag goes up, and then the ring is looked at again: the
// gateway may have read the flag down just before it went up, and skipped the
// wakeup.  The flag comes down however the wait ends, so a reader that is not
// waiting never asks for a wakeup.  The link's reader goroutine alone calls it.
func (p *ShmPair) parkReader() bool {
	fifo := parkFifo(&p.rxPark, p.rx.parkPath)
	if fifo == nil {
		return false
	}
	r := p.rx.ring
	m := memberAt(p.rx.slot)
	r.setU32(m+ams.Shmember_Off_sleeping, 1)
	parked := !p.closed.Load() && !r.hasMsg(r.u64(m+ams.Shmember_Off_offset)) && waitFifo(fifo, parkWait)
	r.setU32(m+ams.Shmember_Off_sleeping, 0)
	return parked
}

// parkWriter parks the out ring's writer on the ring's writer FIFO until the
// gateway frees room and wakes it, the pair closes, or parkWait passes, and
// reports true.  It reports false without waiting when room appeared or the
// pair closed, and when the FIFO cannot be had or waited on, in which case the
// caller retries.  The handshake is the reader's mirrored: the flag goes up,
// and the room is looked at again.  The gateway takes the flag down before it
// wakes the writer; a wait that ends any other way takes it down here.  The
// link's writer goroutine alone calls it.
func (p *ShmPair) parkWriter() bool {
	fifo := parkFifo(&p.txPark, p.txParkPath)
	if fifo == nil {
		return false
	}
	tx := p.tx
	tx.setU32(ams.Shmhdr_Off_writer_sleeping, 1)
	parked := !p.closed.Load() && tx.u64(ams.Shmhdr_Off_woff) >= tx.writeLimit() && waitFifo(fifo, parkWait)
	tx.setU32(ams.Shmhdr_Off_writer_sleeping, 0)
	return parked
}

// parkFifo returns the FIFO at PATH that PARK holds, opening it into PARK when
// no earlier park could.  A failed open leaves PARK empty, so the next park
// tries again, as lib_ams's OpenWakeFifo does: the wake directory may be gone
// for a moment while x2sup remakes the ring.  One goroutine parks at each
// endpoint, so no two open at once.  The store into PARK comes before the park
// looks at closed, and a close stores closed before it looks at PARK, so either
// the park sees the close or the close sees the FIFO and wakes it.
func parkFifo(park *atomic.Pointer[os.File], path string) *os.File {
	if park.Load() == nil {
		park.Store(openParkFifo(path))
	}
	return park.Load()
}

// ownWakeDir reports whether DIR is a wake directory this process may use: a
// directory this account owns with mode 0700.  The segment directory is open to
// every account, so a directory another account made first could hold a FIFO
// planted under the name this process is about to wait on.
func ownWakeDir(dir string) bool {
	info, err := os.Lstat(dir)
	if err != nil || !info.IsDir() || info.Mode().Perm() != 0700 {
		return false
	}
	st, ok := info.Sys().(*syscall.Stat_t)
	return ok && int(st.Uid) == os.Geteuid()
}

// openParkFifo opens the FIFO at PATH, which a peer writes to wake this
// endpoint, making the wake directory and the FIFO when they are missing, as
// lib_ams does at an endpoint's first park.  The FIFO is opened for reading and
// writing, so it never reads as end of file when a waker closes it.  The
// descriptor is opened nonblocking and handed to os.NewFile, which puts it on
// the runtime poller on Linux and macOS alike, so a parked goroutine holds no
// thread.  It returns nil when the directory is not one this process may use,
// or the file is no FIFO.
func openParkFifo(path string) *os.File {
	dir := filepath.Dir(path)
	if err := os.Mkdir(dir, 0700); err != nil && !ownWakeDir(dir) {
		return nil
	}
	// a FIFO that already exists is the one an earlier owner of the endpoint made
	if err := syscall.Mkfifo(path, 0600); err != nil && err != syscall.EEXIST {
		return nil
	}
	fd, err := syscall.Open(path, syscall.O_RDWR|syscall.O_NONBLOCK|syscall.O_NOFOLLOW|syscall.O_CLOEXEC, 0)
	if err != nil {
		return nil
	}
	var st syscall.Stat_t
	if syscall.Fstat(fd, &st) != nil || uint32(st.Mode)&syscall.S_IFMT != syscall.S_IFIFO {
		syscall.Close(fd)
		return nil
	}
	return os.NewFile(uintptr(fd), path)
}

// waitFifo waits up to TIMEOUT for a byte on FIFO, then reads every byte
// waiting, and reports false when the wait failed and waited for nothing.
// Wakeups that arrive before the drain read as one: each says only that the
// peer moved, and one look at the ring answers all of them.  A FIFO the runtime
// poller refused takes no deadline, so it reports false and the caller polls.
func waitFifo(fifo *os.File, timeout time.Duration) bool {
	raw, err := fifo.SyscallConn()
	if err != nil || fifo.SetReadDeadline(time.Now().Add(timeout)) != nil {
		return false
	}
	err = raw.Read(func(fd uintptr) bool {
		got := false
		var b [64]byte
		for {
			n, err := syscall.Read(int(fd), b[:])
			if err != nil || n <= 0 {
				return got
			}
			got = true
		}
	})
	return err == nil || errors.Is(err, os.ErrDeadlineExceeded)
}

// poke writes one byte to FIFO, which this process parks on, so that a wait in
// progress on it returns.  A full FIFO already holds a byte, so the write never
// waits for room.
func poke(fifo *os.File) {
	if raw, err := fifo.SyscallConn(); err == nil {
		raw.Write(func(fd uintptr) bool {
			syscall.Write(int(fd), []byte{1})
			return true
		})
	}
}

// wakeReaders wakes every reader of the out ring that parked waiting for a
// message.  The writer goroutine alone calls it, from write.
func (p *ShmPair) wakeReaders() {
	r := p.tx
	for i := 0; i < r.nmember(); i++ {
		m := memberAt(i)
		pid := int(r.u32(m + ams.Shmember_Off_pid))
		if pid > 0 && r.u32(m+ams.Shmember_Off_sleeping) != 0 {
			for len(p.txWake) <= i {
				p.txWake = append(p.txWake, -1)
			}
			wake(&p.txWake[i], p.txWakePrefix+strconv.Itoa(i))
		}
	}
}

// wake writes one byte to the FIFO at PATH, which wakes the lib_ams process
// parked at that ring endpoint.  FD holds the descriptor, which the first wakeup
// opens and every later one reuses.  The FIFO is opened for reading and writing
// and never read: with a read end of its own the descriptor stays good while the
// endpoint passes from one process to the next, and a write never raises
// SIGPIPE.  The descriptor is a raw one, since an os.File would hand a write to
// a full FIFO to the runtime poller and wait.  A FIFO that is missing, or a file
// that is no FIFO, takes no wakeup, and a full FIFO already holds one.  wake
// reports whether FD holds the FIFO, so that the byte went in or the FIFO already
// held one.
func wake(fd *int, path string) bool {
	if *fd < 0 {
		f, err := syscall.Open(path, syscall.O_RDWR|syscall.O_NONBLOCK|syscall.O_NOFOLLOW|syscall.O_CLOEXEC, 0)
		var st syscall.Stat_t
		if err == nil && syscall.Fstat(f, &st) == nil && uint32(st.Mode)&syscall.S_IFMT == syscall.S_IFIFO {
			*fd = f
		} else if err == nil {
			syscall.Close(f)
		}
	}
	if *fd >= 0 {
		syscall.Write(*fd, []byte{1})
	}
	return *fd >= 0
}
