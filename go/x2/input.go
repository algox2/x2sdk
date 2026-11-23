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
// Source: go/x2/input.go
//

// The app's inputs: the sources besides the gateway and the clock that the
// loop waits on.

package x2

import (
	"bufio"
	"bytes"
	"io"
	"reflect"
)

// Input is a source of the app's own work that the loop waits on beside the
// gateway and the clock: the lines of a reader (Lines), or the values of a
// channel (Chan).  The loop takes one item of an input at a time and calls the
// app's function for it on its own goroutine, and it delivers every event that
// function's calls made before it takes the next input.  An input belongs to
// one Run.
type Input struct {
	ch    reflect.Value                                  // the channel the loop receives the items from
	take  func(c *Client, v reflect.Value, ok bool) bool // calls the app's function for one item, and says whether the input ended
	start func(quit <-chan struct{})                     // starts what feeds ch, when something does
	held  bool                                           // the app holds the input (Hold)
	ended bool                                           // the input ended, and its end function ran
}

// Hold stops the loop taking items from the input while HELD, and lets it take
// them again after.  An app holds an input while it has no room for more of
// its work, such as a producer whose records wait for pubcredit or for a
// reopen.  Call it on the loop's goroutine: from a handler or an input's
// function.
func (in *Input) Hold(held bool) {
	in.held = held
}

// lineItem is one item of a Lines input: a line, or the end of the reader with
// the error that ended it.
type lineItem struct {
	line []byte
	end  bool
	err  error
}

// Lines returns an input of the lines of R.  The loop calls LINE with each
// line, its newline taken off and every other byte kept, a carriage return
// included, and END once R ends, with the error that ended it, or nil at the
// end of file.  A last line without a newline is a line too.  A goroutine of
// its own reads R and hands the loop each line; it stops when Run returns,
// once the read it waits in returns.  A line is the app's to keep.
func Lines(r io.Reader, line func(c *Client, line []byte), end func(c *Client, err error)) *Input {
	ch := make(chan lineItem, 256)
	in := &Input{ch: reflect.ValueOf(ch)}
	in.start = func(quit <-chan struct{}) {
		go readLines(r, ch, quit)
	}
	in.take = func(c *Client, v reflect.Value, _ bool) bool {
		item := v.Interface().(lineItem)
		if item.end {
			if end != nil {
				end(c, item.err)
			}
			return true
		}
		line(c, item.line)
		return false
	}
	return in
}

// readLines reads R and sends each line on CH, then its end, until QUIT
// closes.
func readLines(r io.Reader, ch chan<- lineItem, quit <-chan struct{}) {
	br := bufio.NewReaderSize(r, 1<<16)
	for {
		line, err := br.ReadBytes('\n')
		item := lineItem{line: bytes.TrimSuffix(line, []byte("\n"))}
		if len(line) > 0 {
			select {
			case ch <- item:
			case <-quit:
				return
			}
		}
		if err != nil {
			if err == io.EOF {
				err = nil
			}
			select {
			case ch <- lineItem{end: true, err: err}:
			case <-quit:
			}
			return
		}
	}
}

// Chan returns an input of the values of CH, which any goroutine may send on.
// The loop calls TAKE with each value, and END once CH is closed.  This is how
// a value crosses from another goroutine to the loop's: the client and the
// state the handlers use belong to the loop's goroutine alone.
func Chan[T any](ch <-chan T, take func(c *Client, v T), end func(c *Client)) *Input {
	in := &Input{ch: reflect.ValueOf(ch)}
	in.take = func(c *Client, v reflect.Value, ok bool) bool {
		if !ok {
			if end != nil {
				end(c)
			}
			return true
		}
		x, _ := v.Interface().(T)
		take(c, x)
		return false
	}
	return in
}
