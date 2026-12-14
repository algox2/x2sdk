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
// Source: rs/x2/tests/gateway/mod.rs
//

//! A gateway that serves one connection after another, enough of one for a
//! client to log in, open a stream, publish, sync, fetch and close.  Every open
//! answers the one stream, stream 1 of partition 0, and the store keeps its
//! records across connections.  A test sets faults on the store: a connection
//! cut when a record arrives, a record rejected, a write role revoked.  A key
//! query finds the records a test files under its key, as /sys/schema keeps a
//! layout and the record of a type number.

#![allow(dead_code)]

use std::io::{Read, Write};
use std::net::{TcpListener, TcpStream};
use std::sync::atomic::{AtomicBool, Ordering};
use std::sync::{Arc, Mutex};
use std::thread::{self, JoinHandle};
use std::time::Duration;
use x2gen::Encode;
use x2gen::algo::{SeqType, Signature, UnTime};
use x2gen::x2::*;

/// The stream every open answers: stream 1 of partition 0.
pub fn sid() -> StreamId {
    let mut id = StreamId::default();
    id.set_part(0);
    id.set_stream(1);
    id
}

/// Stream N of partition 0, the id of an open of the Nth name of Store::more.
fn stream_n(n: u64) -> StreamId {
    let mut id = StreamId::default();
    id.set_part(0);
    id.set_stream(n);
    id
}

/// The partition of sid(), which pubcredit is granted on.
pub fn part() -> StreamId {
    let mut id = StreamId::default();
    id.set_part(0);
    id
}

/// The pubcredit a connection is granted at a write open, in bytes.
pub const GRANT: u64 = 400;

/// What the gateway keeps across connections, and the faults a test sets.
#[derive(Default)]
pub struct Store {
    /// The stream's records, each an x2.RawMsg frame.
    pub recs: Vec<Vec<u8>>,
    /// More streams that a read may open, each a name and its records: an open
    /// of the Kth name answers stream K+2 of partition 0, and a fetch of that
    /// stream reads its records.  Every other name answers sid().
    pub more: Vec<(String, Vec<Vec<u8>>)>,
    /// The connections accepted so far.
    pub nconn: u32,
    /// The seqno of every Seqmsg read, with the connection it came on.
    pub seqs: Vec<(u32, u64)>,
    /// The next Seqmsg is rejected as a duplicate.
    pub reject: bool,
    /// The next Seqmsg is answered by revoking the write role.
    pub revoke: bool,
    /// A Seqmsg that arrives while the stream holds this many records is
    /// dropped, as a record the connection took with it, and the connection
    /// is cut.
    pub lose_at: Option<usize>,
    /// The first close of the stream is not answered, and its connection is
    /// cut.
    pub cut_close: bool,
    /// The connect answer agrees to the heartbeats the client asks for, so the
    /// client beats once a second, and each beat lets a fetch take the
    /// records that arrived since the last frame.  The gateway sends no beat
    /// of its own, so the client drops a connection after ten seconds.
    pub hb: bool,
    /// The command lines the gateway received, in order.
    pub cmds: Vec<String>,
    /// Command lines that fail, each with its stderr text.
    pub cmd_fail: Vec<(String, String)>,
    /// Command lines that succeed with stderr text, each with its text.
    pub cmd_note: Vec<(String, String)>,
    /// The next command is not answered, and its connection is cut.
    pub cut_cmd: bool,
    /// The keys a key query finds, on any stream, each with the messages,
    /// back to back, of the record that holds it.  A key query is answered by
    /// one x2.GUQueryRecMsg whose record is a Txnmsg of those messages on the
    /// queried stream, and then by its end.  A key the gateway holds none of
    /// is answered by the end alone.
    pub keys: Vec<(String, Vec<u8>)>,
    /// The key of every key query read, with the connection it came on.
    pub queries: Vec<(u32, String)>,
    /// The next key query is not answered, and its connection is cut.
    pub cut_query: bool,
    /// Stream names whose open the gateway refuses, as it refuses /refused.
    pub refuse: Vec<String>,
    /// The cluster's acklevel, which the connect answer carries.
    pub acklevel: u8,
    /// Every fetch read: its connection, beg_seq, end_seq and acklevel, and
    /// how many command lines the gateway had read by then.
    pub fetches: Vec<(u32, u64, u64, u8, usize)>,
    /// The next fetch ends with retcode 1 and no record, and its connection
    /// is cut.
    pub fail_fetch: bool,
    /// The eof reports the gateway sent.  A connection keeps one eof watch,
    /// as x2gw keeps one per session and acklevel, and every report carries
    /// the request id of the watch's last add.  An add, and each record that
    /// arrives while the watch stands, sends a report of the stream's eof.
    pub neof: usize,
    /// The client metric messages read, as text: `def <conn> <index> <name>`,
    /// `pub <conn> <index> <value> <n>`, `undef <conn> <index>` and
    /// `end <conn>` for an end request.  A definition whose name is in
    /// `refuse_metric` is refused with Unauthorized, under its request id.
    pub metrics: Vec<String>,
    pub refuse_metric: Vec<String>,
    /// The connection is dropped once, after the first metric value it reads.
    pub cut_metric: bool,
}

impl Store {
    /// Returns the stream that an open of NAME answers.
    fn open_sid(&self, name: &[u8]) -> StreamId {
        match self.more.iter().position(|(n, _)| n.as_bytes() == name) {
            Some(k) => stream_n(k as u64 + 2),
            None => sid(),
        }
    }

    /// Returns the records of stream SID.
    fn recs_of(&self, id: StreamId) -> &[Vec<u8>] {
        match self
            .more
            .iter()
            .enumerate()
            .find(|(k, _)| stream_n(*k as u64 + 2) == id)
        {
            Some((_, (_, recs))) => recs,
            None => &self.recs,
        }
    }

    /// Returns the text of each record.
    pub fn texts(&self) -> Vec<String> {
        self.recs
            .iter()
            .map(|r| String::from_utf8_lossy(RawMsg::decode(r).unwrap().data).into_owned())
            .collect()
    }
}

/// A fetch the gateway carries on one connection, of stream SID.
struct Live {
    id: RequestId,
    sid: StreamId,
    next: u64,
    end: u64,
}

fn send<M: Encode>(sock: &mut TcpStream, msg: &M) {
    let mut buf = vec![];
    msg.encode_into(&mut buf);
    let _ = sock.write_all(&buf);
}

fn recv(sock: &mut TcpStream) -> Option<Vec<u8>> {
    let mut head = [0; 8];
    sock.read_exact(&mut head).ok()?;
    let n = u32::from_le_bytes(head[4..].try_into().unwrap()) as usize;
    let mut buf = vec![0; n];
    buf[..8].copy_from_slice(&head);
    sock.read_exact(&mut buf[8..]).ok()?;
    Some(buf)
}

/// Returns the frames of BUF, back to back.
pub fn frames(buf: &[u8]) -> Vec<Vec<u8>> {
    let mut ret = vec![];
    let mut pos = 0;
    while pos + 8 <= buf.len() {
        let n = u32::from_le_bytes(buf[pos + 4..pos + 8].try_into().unwrap()) as usize;
        ret.push(buf[pos..pos + n].to_vec());
        pos += n;
    }
    ret
}

/// Sends the records of STORE that fetch LIVE has not had, the first two of
/// the stream as one record of two messages, and the fetch's end once its
/// range is delivered.  Returns false once the fetch ended.
fn serve(sock: &mut TcpStream, store: &Store, live: &mut Live) -> bool {
    let recs = store.recs_of(live.sid);
    while live.next < live.end && (live.next as usize) < recs.len() {
        let pos = live.next;
        let n = if pos == 0 && recs.len() >= 2 && live.end >= 2 {
            2
        } else {
            1
        };
        let payload: Vec<u8> = recs[pos as usize..(pos + n) as usize].concat();
        send(
            sock,
            &Txnmsg {
                stream_id: live.sid,
                part_seq: SeqType { value: pos },
                stream_seq: SeqType { value: pos },
                lane_seq: SeqType { value: u64::MAX },
                event_time: UnTime {
                    value: 1_000 + pos as i64,
                },
                seq_time: UnTime {
                    value: 2_000 + pos as i64,
                },
                nmsg: n as u16,
                payload: &payload,
                ..Default::default()
            },
        );
        live.next += n;
    }
    if live.next >= live.end {
        send(
            sock,
            &GUEndRequestMsg {
                request_id: live.id,
                ..Default::default()
            },
        );
        return false;
    }
    true
}

/// Sends the eof report of WATCH, the request id of the connection's eof
/// watch, if any: the eof of the stream at the live edge and at every level.
fn report_eof(sock: &mut TcpStream, store: &mut Store, watch: Option<RequestId>) {
    if let Some(id) = watch {
        store.neof += 1;
        let eof = SeqType {
            value: store.recs.len() as u64,
        };
        send(
            sock,
            &GUEofMsg {
                request_id: id,
                stream_id: sid(),
                acklevel: store.acklevel,
                eof,
                eof_level: eof,
                ..Default::default()
            },
        );
    }
}

/// Answers the command under ID as x2gw does: the stderr text STDERR, if any,
/// the x2rest.Cmdstat footer with STATUS on stdout, and the end of the request
/// with retcode 0.
fn answer_cmd(sock: &mut TcpStream, id: RequestId, stderr: Option<&str>, status: i64) {
    if let Some(text) = stderr {
        let text = format!("{text}\n");
        send(
            sock,
            &GUCmdOutputMsg {
                request_id: id,
                logcat: b"stderr",
                text: text.as_bytes(),
                ..Default::default()
            },
        );
    }
    let footer = format!("x2rest.Cmdstat  lines:0  status:{status}  benign:N\n");
    send(
        sock,
        &GUCmdOutputMsg {
            request_id: id,
            logcat: b"stdout",
            text: footer.as_bytes(),
            ..Default::default()
        },
    );
    send(
        sock,
        &GUEndRequestMsg {
            request_id: id,
            text: b"done",
            ..Default::default()
        },
    );
}

/// Serves one connection on SOCK until the client hangs up or a fault cuts
/// it.
fn conn(mut sock: TcpStream, store: &Mutex<Store>) {
    let (nconn, hb) = {
        let mut st = store.lock().unwrap();
        st.nconn += 1;
        (st.nconn, st.hb)
    };
    let Some(connect) = recv(&mut sock) else {
        return;
    };
    let asked = UGConnectMsg::decode(&connect).map_or(0, |m| m.heartbeat);
    send(
        &mut sock,
        &GUConnectMsg {
            heartbeat: if hb { asked } else { 0 },
            acklevel: store.lock().unwrap().acklevel,
            signature: Signature {
                signature: x2gen::Client_Signature,
            },
            ..Default::default()
        },
    );
    if recv(&mut sock).is_none() {
        return;
    }
    send(
        &mut sock,
        &GUAuthMsg {
            status: AuthStatus::success,
            username: b"anon",
            ..Default::default()
        },
    );
    let mut live: Vec<Live> = Vec::new();
    let mut watch: Option<RequestId> = None;
    let mut used = 0u64;
    let mut granted = GRANT;
    while let Some(frame) = recv(&mut sock) {
        let typ = u32::from_le_bytes(frame[..4].try_into().unwrap());
        let st = &mut *store.lock().unwrap();
        match typ {
            UGOpenStreamMsg::TYPE => {
                let m = UGOpenStreamMsg::decode(&frame).unwrap();
                if m.name == b"/refused" || st.refuse.iter().any(|n| n.as_bytes() == m.name) {
                    send(
                        &mut sock,
                        &GUErrorMsg {
                            request_id: m.request_id,
                            reason: Reason::Unauthorized,
                            text: b"no read access",
                        },
                    );
                } else {
                    if m.mode != Openmode::read {
                        send(
                            &mut sock,
                            &GUPubcreditMsg {
                                stream_id: part(),
                                maxbyte: granted,
                            },
                        );
                    }
                    let id = st.open_sid(m.name);
                    send(
                        &mut sock,
                        &GUOpenStreamResponseMsg {
                            request_id: m.request_id,
                            stream_id: id,
                            end_seq: st.recs_of(id).len() as u64,
                            name: m.name,
                            ..Default::default()
                        },
                    );
                }
                send(
                    &mut sock,
                    &GUEndRequestMsg {
                        request_id: m.request_id,
                        ..Default::default()
                    },
                );
            }
            Seqmsg::TYPE => {
                let m = Seqmsg::decode(&frame).unwrap();
                used += frame.len() as u64;
                st.seqs.push((nconn, m.seq.value));
                if st.lose_at == Some(st.recs.len()) {
                    st.lose_at = None;
                    return;
                }
                if std::mem::take(&mut st.reject) {
                    send(
                        &mut sock,
                        &GUAckMsg {
                            stream_id: sid(),
                            beg_seq: m.seq.value,
                            end_seq: m.seq.value,
                            reason: Reason::Duplicate_seqno,
                            ..Default::default()
                        },
                    );
                } else if std::mem::take(&mut st.revoke) {
                    send(
                        &mut sock,
                        &GUCloseStreamMsg {
                            stream_id: sid(),
                            reason: Closereason::revoked,
                        },
                    );
                } else if m.seq.value == st.recs.len() as u64 {
                    st.recs.push(m.payload.to_vec());
                    report_eof(&mut sock, st, watch);
                }
            }
            UGPubcreditMsg::TYPE => {
                // a stall report: room for all the client counted, and more
                let m = UGPubcreditMsg::decode(&frame).unwrap();
                granted = m.nbyte.max(used) + 100_000;
                send(
                    &mut sock,
                    &GUPubcreditMsg {
                        stream_id: part(),
                        maxbyte: granted,
                    },
                );
            }
            UGPubMsg::TYPE => {
                let m = UGPubMsg::decode(&frame).unwrap();
                let beg = st.recs.len() as u64;
                st.recs.extend(frames(m.record));
                report_eof(&mut sock, st, watch);
                send(
                    &mut sock,
                    &GUAckMsg {
                        request_id: m.request_id,
                        stream_id: sid(),
                        beg_seq: beg,
                        end_seq: st.recs.len() as u64,
                        reason: Reason::Success,
                        ..Default::default()
                    },
                );
            }
            UGSyncMsg::TYPE => send(
                &mut sock,
                &GUSyncMsg {
                    stream_id: sid(),
                    eof: st.recs.len() as u64,
                },
            ),
            UGCloseStreamMsg::TYPE => {
                if std::mem::take(&mut st.cut_close) {
                    return;
                }
                send(
                    &mut sock,
                    &GUCloseStreamMsg {
                        stream_id: sid(),
                        reason: Closereason::userreq,
                    },
                );
            }
            UGFetchMsg::TYPE => {
                let m = UGFetchMsg::decode(&frame).unwrap();
                let ncmd = st.cmds.len();
                st.fetches
                    .push((nconn, m.beg_seq, m.end_seq, m.flags.acklevel(), ncmd));
                if std::mem::take(&mut st.fail_fetch) {
                    send(
                        &mut sock,
                        &GUEndRequestMsg {
                            request_id: m.request_id,
                            retcode: 1,
                            ..Default::default()
                        },
                    );
                    return;
                }
                live.push(Live {
                    id: m.request_id,
                    sid: m.stream_id,
                    next: m.beg_seq,
                    end: m.end_seq,
                });
            }
            UGEndRequestMsg::TYPE => {
                let m = UGEndRequestMsg::decode(&frame).unwrap();
                if x2::x2cli::metric_id_q(m.request_id) {
                    st.metrics.push(format!("end {nconn}"));
                }
                let before = live.len();
                live.retain(|l| l.id.value != m.request_id.value);
                let ended = live.len() < before;
                send(
                    &mut sock,
                    &GUEndRequestMsg {
                        request_id: m.request_id,
                        retcode: ended as i32,
                        text: m.text,
                        ..Default::default()
                    },
                );
            }
            UGWatchMsg::TYPE => {
                let m = UGWatchMsg::decode(&frame).unwrap();
                if m.watchtype == Watchtype::eof {
                    watch = (m.verb == Watchverb::add).then_some(m.request_id);
                    report_eof(&mut sock, st, watch);
                }
            }
            UGCmdMsg::TYPE => {
                let m = UGCmdMsg::decode(&frame).unwrap();
                let line = String::from_utf8_lossy(m.payload).into_owned();
                st.cmds.push(line.clone());
                if std::mem::take(&mut st.cut_cmd) {
                    return;
                }
                let text =
                    |l: &[(String, String)]| l.iter().find(|f| f.0 == line).map(|f| f.1.clone());
                match (text(&st.cmd_fail), text(&st.cmd_note)) {
                    (Some(fail), _) => answer_cmd(&mut sock, m.request_id, Some(&fail), 1),
                    (None, note) => answer_cmd(&mut sock, m.request_id, note.as_deref(), 0),
                }
            }
            UGQueryKeyMsg::TYPE => {
                let m = UGQueryKeyMsg::decode(&frame).unwrap();
                let key = String::from_utf8_lossy(Key::decode(m.key).unwrap().key).into_owned();
                st.queries.push((nconn, key.clone()));
                if std::mem::take(&mut st.cut_query) {
                    return;
                }
                if let Some((_, payload)) = st.keys.iter().find(|(k, _)| *k == key) {
                    let mut rec = vec![];
                    Txnmsg {
                        stream_id: m.stream_id,
                        lane_seq: SeqType { value: u64::MAX },
                        nmsg: frames(payload).len() as u16,
                        payload,
                        ..Default::default()
                    }
                    .encode_into(&mut rec);
                    send(
                        &mut sock,
                        &GUQueryRecMsg {
                            request_id: m.request_id,
                            rec: &rec,
                        },
                    );
                }
                send(
                    &mut sock,
                    &GUEndRequestMsg {
                        request_id: m.request_id,
                        ..Default::default()
                    },
                );
            }
            UGDefMetricMsg::TYPE => {
                let m = UGDefMetricMsg::decode(&frame).unwrap();
                let name = String::from_utf8_lossy(m.metric_name).into_owned();
                st.metrics
                    .push(format!("def {nconn} {} {name}", m.metric_index));
                if st.refuse_metric.contains(&name) {
                    send(
                        &mut sock,
                        &GUErrorMsg {
                            request_id: m.request_id,
                            reason: Reason::Unauthorized,
                            text: b"need w on /sys/cap/metric",
                        },
                    );
                }
            }
            UGPubMetricMsg::TYPE => {
                let m = UGPubMetricMsg::decode(&frame).unwrap();
                st.metrics.push(format!(
                    "pub {nconn} {} {} {}",
                    m.metric_index, m.vlast, m.n
                ));
                if std::mem::take(&mut st.cut_metric) {
                    return;
                }
            }
            UGUndefMetricMsg::TYPE => {
                let m = UGUndefMetricMsg::decode(&frame).unwrap();
                st.metrics.push(format!("undef {nconn} {}", m.metric_index));
            }
            _ => {}
        }
        live.retain_mut(|l| serve(&mut sock, st, l));
    }
}

/// A gateway that serves one connection after another until it is dropped.
pub struct Gateway {
    pub addr: String,
    pub store: Arc<Mutex<Store>>,
    stop: Arc<AtomicBool>,
    _thread: Option<JoinHandle<()>>,
}

impl Gateway {
    /// Starts the gateway on a port of this host's.
    pub fn start() -> Gateway {
        let listener = TcpListener::bind("127.0.0.1:0").unwrap();
        listener.set_nonblocking(true).unwrap();
        let addr = listener.local_addr().unwrap().to_string();
        let store = Arc::new(Mutex::new(Store::default()));
        let stop = Arc::new(AtomicBool::new(false));
        let thread = {
            let (store, stop) = (store.clone(), stop.clone());
            thread::spawn(move || {
                while !stop.load(Ordering::SeqCst) {
                    match listener.accept() {
                        Ok((sock, _)) => {
                            sock.set_nonblocking(false).unwrap();
                            sock.set_nodelay(true).unwrap();
                            sock.set_read_timeout(Some(Duration::from_secs(10)))
                                .unwrap();
                            conn(sock, &store);
                        }
                        Err(_) => thread::sleep(Duration::from_millis(5)),
                    }
                }
            })
        };
        Gateway {
            addr,
            store,
            stop,
            _thread: Some(thread),
        }
    }
}

impl Drop for Gateway {
    fn drop(&mut self) {
        self.stop.store(true, Ordering::SeqCst);
    }
}
