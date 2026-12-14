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
// Target: rslib_x2cli (custom) -- The Rust client of X2: the x2cli library, its loop, its tools and its tests
// Source: rs/x2/src/streamid.rs
//

//! The coordinate axes of a stream id: what marks an axis absent, and the
//! container an id names on each of them.
//!
//! A record is written into a stream, through a lane, of a partition, so it
//! states a position on up to three axes at once.  A read names one container --
//! a partition, a stream or a lane -- and every record of that container answers
//! it, whatever the other two axes of the record say.  The projections here turn
//! a record's id into the container a read asked for.
//!
//! They are the client's copy of what x2 keeps in include/x2.inl.h, under the
//! same names.

use x2gen::x2::{StreamId, Txnmsg};

/// The position a record carries on an axis it has none on.  Counting from it
/// would name a real position, so a reader tests for it before doing arithmetic.
pub const SEQ_NONE: u64 = u64::MAX;

/// Returns the partition container of ID: its stream and lane axes absent.
pub(crate) fn part_of(id: StreamId) -> StreamId {
    let mut ret = StreamId::default();
    ret.set_part(id.part());
    ret
}

/// Returns the stream container of ID: its lane axis absent.  An id with no
/// stream axis reduces to its partition container.
pub(crate) fn stream_of(id: StreamId) -> StreamId {
    let mut ret = StreamId::default();
    ret.set_part(id.part());
    ret.set_stream(id.stream());
    ret
}

/// Returns true when ID carries a partition axis.  The null id's partition
/// axis is the absent value, since zero is a real position on every axis.
fn part_present(id: StreamId) -> bool {
    id.part() != StreamId::default().part()
}

/// Returns the lane container of ID: its stream axis absent.
pub(crate) fn lane_of(id: StreamId) -> StreamId {
    let mut ret = StreamId::default();
    ret.set_part(id.part());
    ret.set_lane(id.lane());
    ret
}

/// Returns the container that sequences ID: its partition where it has one,
/// and the stream itself otherwise, since a stream outside any partition is its
/// own log.
pub(crate) fn log_of(id: StreamId) -> StreamId {
    if part_present(id) {
        part_of(id)
    } else {
        stream_of(id)
    }
}

/// Returns the position MSG holds on ID, the container a fetch reads, or [`SEQ_NONE`] when the record occupies
/// no position there.  A lane message the sequencer has not admitted yet occupies
/// its lane alone, so a stream or a partition lookup on one answers `SEQ_NONE`.
/// The record occupies as many positions from the one answered as it carries
/// messages.
///
/// The answer is the first of the primary, stream and lane axes, in that order,
/// whose container is ID and whose position is assigned.  The primary axis is the
/// partition once the record is sequenced, and the lane before that.
pub(crate) fn axis_seq(msg: &Txnmsg, id: StreamId) -> u64 {
    let sealed = msg.part_seq.value != SEQ_NONE;
    let (primary, primary_seq) = if sealed {
        (log_of(msg.stream_id), msg.part_seq.value)
    } else {
        (lane_of(msg.stream_id), msg.lane_seq.value)
    };
    if id.value == primary.value && primary_seq != SEQ_NONE {
        primary_seq
    } else if id.value == stream_of(msg.stream_id).value && msg.stream_seq.value != SEQ_NONE {
        msg.stream_seq.value
    } else if id.value == lane_of(msg.stream_id).value && msg.lane_seq.value != SEQ_NONE {
        msg.lane_seq.value
    } else {
        SEQ_NONE
    }
}
