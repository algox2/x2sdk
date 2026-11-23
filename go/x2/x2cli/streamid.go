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
// Source: go/x2/x2cli/streamid.go
//

// The coordinate axes of a stream id: the container an id names on each of
// them.
//
// A record is written into a stream, through a lane, of a partition, so it
// states a position on up to three axes at once.  A read names one container,
// a partition or a stream, and every record of that container answers it.  The
// projections here turn an id into the container a read or a write names.
//
// They are the client's copy of what x2 keeps in include/x2.inl.h, under the
// same names.

package x2cli

import (
	"algox2/go/gen/x2"
)

// partOf returns the partition container of ID: its stream and lane axes absent.
func partOf(id x2.StreamId) x2.StreamId {
	var ret x2.StreamId
	ret.Init()
	ret.SetPart(id.Part())
	return ret
}

// streamOf returns the stream container of ID: its lane axis absent.  An id with
// no stream axis reduces to its partition container.
func streamOf(id x2.StreamId) x2.StreamId {
	var ret x2.StreamId
	ret.Init()
	ret.SetPart(id.Part())
	ret.SetStream(id.Stream())
	return ret
}
