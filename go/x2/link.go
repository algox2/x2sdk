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
// Source: go/x2/link.go
//

// The loop's transport: the links a connection runs over, the goroutines that
// move a link's bytes, and the framing of what a link reads.
//
// A link has two goroutines.  Its reader reads the link, frames what it read,
// and hands the loop runs of whole frames.  Its writer writes the buffers the
// loop hands it.  Neither holds state that the loop or the app reads: each
// moves bytes, and says on a channel what came of it.

package x2

import (
	"context"
	"encoding/binary"
	"fmt"
	"io"
	"net"
	"strings"
	"sync/atomic"

	"algox2/go/lib_ams"
)

const (
	// the bytes a read of the link asks for
	chunkSize = 1 << 20
	// the largest frame the gateway may send
	frameMax = 100 << 20
	// the range of the message types that the x2cli library takes and makes
	// for the app and the loop, which no gateway sends
	cliTypeMin = 3200
	cliTypeMax = 3299
)

// link is what a connection runs over: a TCP socket to a gateway port, or the
// shm pair x2sup gives a native-api userproc.  Both carry the same frames.
type link interface {
	// read reads into BUF and returns the bytes read, zero at end of file.
	read(buf []byte) (int, error)
	// write writes BUF, which holds whole frames.
	write(buf []byte) error
	// shutdown ends the link, so a read or write in progress returns.  What the
	// link holds beyond its descriptors stays: a goroutine may be walking it.
	shutdown()
	// abandon gives back everything the link holds.  Only a link that nothing
	// runs over any longer takes it.
	abandon()
}

// tcpLink is a link over a socket to a gateway's x2 port.
type tcpLink struct {
	nc net.Conn
}

func (l *tcpLink) read(buf []byte) (int, error) {
	return l.nc.Read(buf)
}

func (l *tcpLink) write(buf []byte) error {
	_, err := l.nc.Write(buf)
	return err
}

func (l *tcpLink) shutdown() {
	l.nc.Close()
}

func (l *tcpLink) abandon() {
	l.nc.Close()
}

// The -proc: argument of a native-api userproc is lib_ams's, and the loop
// attaches the ring pair it names.  An app reads it under these names for
// Options.Proc.
type ProcSpec = lib_ams.ProcSpec

var (
	ProcArg       = lib_ams.ProcArg
	Args          = lib_ams.Args
	ParseProcSpec = lib_ams.ParseProcSpec
)

// shmLink is a link over the ring pair of a native-api userproc.
type shmLink struct {
	pair *lib_ams.ShmPair
}

func (l *shmLink) read(buf []byte) (int, error) {
	return l.pair.Read(buf)
}

func (l *shmLink) write(buf []byte) error {
	return l.pair.Write(buf)
}

func (l *shmLink) shutdown() {
	l.pair.Close()
}

func (l *shmLink) abandon() {
	l.pair.DestroyUnstarted()
}

// DialGw dials the gateway ADDR as Run dials a gateway of Options.Gw, and gives
// up when CTX ends.  An ADDR holding a slash is the gateway's unix-domain socket
// file, as lib_x2cli reads one, and any other is a host:port.  An
// Options.Dialer that wraps the connection, to watch it or count its bytes,
// dials with it.  A host:port is dialed over IPv4 alone, as lib_x2cli resolves
// it, so a loopback name (localhost, or an empty host) reaches 127.0.0.1, the
// address the instance judge took for the instance's gateway, and never an
// [::1] socket another account may bind.
func DialGw(ctx context.Context, addr string) (net.Conn, error) {
	var d net.Dialer
	network := "tcp4"
	if strings.ContainsRune(addr, '/') {
		network = "unix"
	}
	nc, err := d.DialContext(ctx, network, addr)
	if err != nil {
		return nil, fmt.Errorf("x2: %w", err)
	}
	if tcp, ok := nc.(*net.TCPConn); ok {
		tcp.SetNoDelay(true)
		tcp.SetReadBuffer(2 << 20)
		tcp.SetWriteBuffer(2 << 20)
	}
	return nc, nil
}

// frameType returns the type word of the frame at the head of FRAME, which holds
// at least a message header.
func frameType(frame []byte) uint32 {
	return binary.LittleEndian.Uint32(frame)
}

// frameLength returns the length word of the frame at the head of FRAME.
func frameLength(frame []byte) int {
	return int(binary.LittleEndian.Uint32(frame[4:]))
}

// peekFrame returns the length of the frame at the head of BUF when its header
// is there, and zero when BUF is shorter than a header.  A length outside the
// range a frame may have is an error, and so is a frame of the range of types
// the x2cli library takes and makes, which no gateway sends.
func peekFrame(buf []byte) (int, error) {
	if len(buf) < 8 {
		return 0, nil
	}
	n := frameLength(buf)
	if n < 8 || n > frameMax {
		return 0, fmt.Errorf("x2: frame length %d out of range", n)
	}
	if t := frameType(buf); t >= cliTypeMin && t <= cliTypeMax {
		return 0, fmt.Errorf("x2: frame type %d is no gateway frame", t)
	}
	return n, nil
}

// readChunk is what a link's reader hands the loop: a run of whole frames, or
// the end of the link.  BAD says the reader could not frame what it read.
type readChunk struct {
	buf []byte
	err error
	bad bool
}

// wrote is what a link's writer tells the loop once it wrote BUF, or failed to
// with ERR.
type wrote struct {
	ls  *linkState
	buf []byte
	err error
}

// linkState is the current connection's link and the loop's side of its two
// goroutines.  The loop alone touches it, but for the channels and the count of
// its users.
type linkState struct {
	addr  string // the gateway address it was dialed to, from Options.Gw
	l     link
	readc chan readChunk // runs of frames the reader read
	spare chan []byte    // read buffers the loop is done with, for the reader
	wc    chan []byte    // the buffer the writer writes next
	stop  chan struct{}  // closed when the loop lets go of the link
	wbuf  []byte         // frames the writer has not taken
	out   []byte         // the buffer the writer holds; nil while it holds none
	free  []byte         // a written buffer, for the next wbuf
	// users counts the users of the link: the loop while the link is current,
	// its reader and its writer.  The last one to let go gives everything back
	// (abandon), so a ring is never unmapped under a goroutine walking it.
	users atomic.Int32
}

// release lets go of the link, and gives it back when nothing else holds it.
func (ls *linkState) release() {
	if ls.users.Add(-1) == 0 {
		ls.l.abandon()
	}
}

// unsent returns the bytes the loop took for the gateway on this link and the
// writer has not written.
func (ls *linkState) unsent() int {
	return len(ls.wbuf) + len(ls.out)
}

// readLoop runs the reader of link LS.  It reads the link, hands the loop each
// run of whole frames it read, and keeps the head of a frame that has not come
// whole for the next read.  A frame whose length is out of range, or whose type
// is the x2cli library's, ends it with BAD, and so does a read that fails or
// ends, with the error.
func readLoop(ls *linkState) {
	defer ls.release()
	buf := make([]byte, chunkSize)
	filled := 0
	for {
		got, err := ls.l.read(buf[filled:])
		if err == nil && got == 0 {
			err = io.EOF
		}
		if err != nil {
			hand(ls, readChunk{err: err})
			return
		}
		filled += got
		walked, need := 0, 0
		var bad error
		for {
			n, perr := peekFrame(buf[walked:filled])
			if perr != nil {
				bad = perr
				break
			}
			if n == 0 || walked+n > filled {
				need = n
				break
			}
			walked += n
		}
		if walked > 0 {
			next := spareBuf(ls, max(chunkSize, need))
			copy(next, buf[walked:filled])
			if !hand(ls, readChunk{buf: buf[:walked]}) {
				return
			}
			filled -= walked
			buf = next
		}
		if bad != nil {
			hand(ls, readChunk{bad: true, err: bad})
			return
		}
		if need > len(buf) {
			grown := make([]byte, need)
			copy(grown, buf[:filled])
			buf = grown
		}
	}
}

// hand hands the loop RC from link LS's reader, and returns false when the loop
// let go of the link first.
func hand(ls *linkState, rc readChunk) bool {
	select {
	case ls.readc <- rc:
		return true
	case <-ls.stop:
		return false
	}
}

// spareBuf returns a read buffer of at least N bytes: one the loop is done
// with, or a new one.
func spareBuf(ls *linkState, n int) []byte {
	select {
	case b := <-ls.spare:
		if cap(b) >= n {
			return b[:cap(b)]
		}
	default:
	}
	return make([]byte, n)
}

// writeLoop runs the writer of link LS: it writes each buffer the loop hands it
// and tells the loop on DONE, until the loop lets go of the link.
func writeLoop(ls *linkState, done chan<- any, quit <-chan struct{}) {
	defer ls.release()
	for buf := range ls.wc {
		err := ls.l.write(buf)
		select {
		case done <- wrote{ls: ls, buf: buf, err: err}:
		case <-quit:
			return
		}
		if err != nil {
			return
		}
	}
}
