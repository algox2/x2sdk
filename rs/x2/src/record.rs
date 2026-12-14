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
// Source: rs/x2/src/record.rs
//

//! A record's messages, as an app takes them from UARecordsMsg: each with its
//! position on the axis the fetch reads and the record's carrier fields.

use x2gen::x2::{EventTimeMsg, KeyedMsg, RawMsg, StreamId, Txnmsg, UARecordsMsg};

use crate::streamid::{SEQ_NONE, axis_seq};

/// One message of a record that a fetch delivered.
#[derive(Debug, Clone, Copy)]
pub struct Rec<'a> {
    /// The message's position on the stream, partition or lane the fetch
    /// reads.
    pub seq: u64,
    /// The record's position on its partition, or SEQ_NONE when it has none.
    pub part_seq: u64,
    /// When the sequencer sequenced the record, in nanoseconds since the Unix
    /// epoch; the partition's order agrees with it.
    pub seq_time: i64,
    /// The message's event time, its x2.EventTimeMsg's, else the record's publish
    /// time, in nanoseconds since the Unix epoch.
    pub event_time: i64,
    /// The data of an x2.RawMsg, or any other payload whole, header included.
    /// Valid only during the call.
    pub data: &'a [u8],
    /// The payload whole, header included.  Valid only during the call.
    pub payload: &'a [u8],
}

/// Returns SEQ advanced by K, leaving an absent position absent.
fn seq_add(seq: u64, k: u64) -> u64 {
    if seq == SEQ_NONE { seq } else { seq + k }
}

/// Returns the length of the frame at the head of BUF, or None when BUF is
/// shorter than a header or the length it declares runs past BUF.
fn frame_length(buf: &[u8]) -> Option<usize> {
    if buf.len() < 8 {
        return None;
    }
    let len = u32::from_le_bytes([buf[4], buf[5], buf[6], buf[7]]) as usize;
    (8..=buf.len()).contains(&len).then_some(len)
}

/// Returns the bytes of the record PAYLOAD holds: the data of an x2.RawMsg, and
/// any other payload whole.
fn record_data(payload: &[u8]) -> &[u8] {
    let record = payload.len() >= 8
        && u32::from_le_bytes([payload[0], payload[1], payload[2], payload[3]]) == RawMsg::TYPE;
    match record.then(|| RawMsg::decode(payload)) {
        Some(Ok(rec)) => rec.data,
        _ => payload,
    }
}

/// Returns the event time of the stored message PAYLOAD: the one its
/// x2.EventTimeMsg carries, under its key when it is keyed, else DFLT
/// (x2::GetEventTime).
fn event_time(payload: &[u8], dflt: i64) -> i64 {
    let type_of = |b: &[u8]| (b.len() >= 8).then(|| u32::from_le_bytes([b[0], b[1], b[2], b[3]]));
    let body = match type_of(payload) {
        Some(KeyedMsg::TYPE) => KeyedMsg::decode(payload).map_or(payload, |k| k.payload),
        _ => payload,
    };
    match type_of(body) {
        Some(EventTimeMsg::TYPE) => EventTimeMsg::decode(body).map_or(dflt, |d| d.event_time.value),
        _ => dflt,
    }
}

/// Returns each message of the record that REC delivered and its fetch had not
/// delivered before, the messages [skip, nmsg) of the x2.Txnmsg it carries,
/// with its position on AXIS, the stream, partition or lane id the fetch reads,
/// and the record's carrier fields.  A record that does not decode, or holds
/// no position on AXIS, yields nothing.
pub fn messages<'a>(
    rec: &UARecordsMsg<'a>,
    axis: StreamId,
) -> impl Iterator<Item = Rec<'a>> + use<'a> {
    let skip = rec.skip as usize;
    let txn = Txnmsg::decode(rec.txnmsg).ok();
    txn.into_iter()
        .flat_map(move |t| txn_messages(&t, axis))
        .skip(skip)
}

/// Returns each message of the record MSG with its position on AXIS, the
/// stream, partition or lane id a fetch reads, and its carrier fields.  A
/// record that holds no position on AXIS yields nothing.
fn txn_messages<'a>(msg: &Txnmsg<'a>, axis: StreamId) -> impl Iterator<Item = Rec<'a>> + use<'a> {
    let base = axis_seq(msg, axis);
    let mut rest = if base == SEQ_NONE {
        &[][..]
    } else {
        msg.payload
    };
    let (part_seq, seq_time, publish_time) =
        (msg.part_seq.value, msg.seq_time.value, msg.event_time.value);
    (0..u64::from(msg.nmsg.max(1))).map_while(move |k| {
        let len = frame_length(rest)?;
        let payload = &rest[..len];
        rest = &rest[len..];
        Some(Rec {
            seq: base + k,
            part_seq: seq_add(part_seq, k),
            seq_time,
            event_time: event_time(payload, publish_time),
            data: record_data(payload),
            payload,
        })
    })
}

#[cfg(test)]
mod tests {
    use super::*;
    use x2gen::Encode;
    use x2gen::algo::UnTime;

    /// Encode a keyed message dated 7, a bare one and a dated one that is not
    /// keyed, and check that event_time gives 7, the fallback 1000 and 9.
    #[test]
    fn message_event_time() {
        let mut raw = Vec::new();
        RawMsg { data: b"a" }.encode_into(&mut raw);
        let mut dated = Vec::new();
        EventTimeMsg {
            event_time: UnTime { value: 7 },
            payload: &raw,
        }
        .encode_into(&mut dated);
        let mut keyed = Vec::new();
        KeyedMsg {
            key: b"k",
            payload: &dated,
            ..Default::default()
        }
        .encode_into(&mut keyed);
        let mut bare = Vec::new();
        EventTimeMsg {
            event_time: UnTime { value: 9 },
            payload: &raw,
        }
        .encode_into(&mut bare);
        let got = [
            event_time(&keyed, 1000),
            event_time(&raw, 1000),
            event_time(&bare, 1000),
        ];
        assert_eq!(got, [7, 1000, 9]);
    }
}
