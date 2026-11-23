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
// Source: rs/x2/src/run.rs
//

//! The loop: [`run`], the app's [`Input`]s and [`Feed`]s, and the threads that
//! move bytes into the loop.
//!
//! The loop is a standard event loop.  One thread, the one that calls `run`,
//! waits for the next input and handles it to completion before it takes the
//! next.  An input is a frame of the connection's bytes, the timer, the end of
//! a dial, or an item of an input the app registered: a line, or a value
//! another thread fed it.  Handling an input means calling the x2cli library
//! with it, or the app's function for it, and then handing every event the
//! x2cli library produced to the app's handler, in order.
//!
//! Other threads only move bytes.  A dial thread connects, a reader thread
//! reads the connection, a writer thread writes it, and a line thread reads the
//! app's reader.  Each puts what it got in a queue and rings the loop's bell.
//! The loop takes the inputs in the order they arrived, which a stamp on each
//! queued item records.

use std::collections::VecDeque;
use std::io::{self, BufRead};
use std::sync::atomic::{AtomicU64, AtomicUsize, Ordering};
use std::sync::{Arc, Condvar, Mutex, MutexGuard, OnceLock};
use std::thread;
use std::time::{Duration, Instant, SystemTime, UNIX_EPOCH};

use x2gen::x2::Reason;

use crate::client::{Client, Event, Handler};
use crate::link::{Link, Target, err_text, timeout_text};
use crate::x2cli::{Config, X2cli};
use crate::{Error, Options};

/// How often the loop tells the x2cli library the time, which drives the
/// heartbeat, the backoff and the dial deadline.
const TICK: Duration = Duration::from_millis(100);
/// The largest frame the gateway may send.
const FRAME_MAX: usize = 100 << 20;
/// The bytes a read of the connection asks for.
const CHUNK: usize = 1 << 20;
/// The bytes of the connection a reader thread queues before it stops reading,
/// so a loop that falls behind, or holds the input (ReadPause), leaves the rest
/// to the gateway.
const RX_MAX: usize = 16 << 20;
/// The bytes of lines a line thread queues before it stops reading.
const LINES_MAX: usize = 1 << 20;
/// The first type of the UA messages, which no gateway sends, and the first
/// type past their range.
const UA_BEG: u32 = 3200;
const UA_END: u32 = 3300;

/// Returns the lock guard of MUTEX, whether or not a thread panicked holding it.
fn lock<T>(mutex: &Mutex<T>) -> MutexGuard<'_, T> {
    mutex.lock().unwrap_or_else(|e| e.into_inner())
}

/// Returns the time now, ns since the Unix epoch.
fn now_ns() -> u64 {
    SystemTime::now()
        .duration_since(UNIX_EPOCH)
        .map_or(0, |d| d.as_nanos() as u64)
}

/// The loop's bell, which the threads that feed it ring after they queue
/// something, and the counter that stamps what they queue.
pub(crate) struct Shared {
    rung: Mutex<bool>,
    cv: Condvar,
    clock: AtomicU64,
    /// The bell of an async loop, which awaits it.
    #[cfg(feature = "tokio")]
    pub(crate) notify: ::tokio::sync::Notify,
}

impl Shared {
    fn new() -> Shared {
        Shared {
            rung: Mutex::new(false),
            cv: Condvar::new(),
            clock: AtomicU64::new(0),
            #[cfg(feature = "tokio")]
            notify: ::tokio::sync::Notify::new(),
        }
    }

    /// Returns the stamp of an item queued now, which orders it after every
    /// item queued before.
    fn stamp(&self) -> u64 {
        self.clock.fetch_add(1, Ordering::Relaxed) + 1
    }

    /// Wakes the loop.
    fn ring(&self) {
        *lock(&self.rung) = true;
        self.cv.notify_one();
        #[cfg(feature = "tokio")]
        self.notify.notify_one();
    }

    /// Blocks until the bell rings or TIMEOUT passes.
    fn wait(&self, timeout: Duration) {
        let mut rung = lock(&self.rung);
        if !*rung {
            rung = self
                .cv
                .wait_timeout(rung, timeout)
                .unwrap_or_else(|e| e.into_inner())
                .0;
        }
        *rung = false;
    }
}

/// What a queue holds at its head: an item, or the end of the input with the
/// error that ended it.
enum Head<T> {
    Item(T),
    End(Option<io::Error>),
}

/// A queue that a thread fills and the loop empties, in the order of the
/// stamps on its items.
struct Queue<T> {
    state: Mutex<QueueState<T>>,
    /// Signaled when the loop takes an item, for a filler waiting for room.
    space: Condvar,
    /// The weight past which a filler waits, unless the queue is empty.
    cap: usize,
    /// The loop's bell, which run hands every queue as it starts.
    shared: OnceLock<Arc<Shared>>,
}

struct QueueState<T> {
    /// The items with their stamps and weights.
    items: VecDeque<(u64, T, usize)>,
    weight: usize,
    /// The end of the input, with its stamp, once it came.
    end: Option<(u64, Option<io::Error>)>,
    /// The loop took the end, or is done with the queue: no item goes in.
    closed: bool,
    /// The fillers waiting for room.
    nwait: usize,
}

impl<T> Queue<T> {
    fn new(cap: usize) -> Queue<T> {
        Queue {
            state: Mutex::new(QueueState {
                items: VecDeque::new(),
                weight: 0,
                end: None,
                closed: false,
                nwait: 0,
            }),
            space: Condvar::new(),
            cap,
            shared: OnceLock::new(),
        }
    }

    /// Hands the queue the loop's bell SHARED, and rings it when something
    /// waits already.
    fn attach(&self, shared: &Arc<Shared>) {
        let _ = self.shared.set(shared.clone());
        if self.head().is_some() {
            shared.ring();
        }
    }

    /// Returns the stamp of an item queued now: 0 before the loop starts.
    fn stamp(&self) -> u64 {
        self.shared.get().map_or(0, |s| s.stamp())
    }

    /// Rings the loop's bell, once there is one.
    fn ring(&self) {
        if let Some(s) = self.shared.get() {
            s.ring();
        }
    }

    /// Queues ITEM of WEIGHT, waiting while the queue holds items of more than
    /// its cap.  Returns false, and drops ITEM, once the queue is closed or
    /// ended.  Only an item that finds the queue empty rings the loop's bell,
    /// since the loop sleeps only while no input it may take from has a head.
    fn push(&self, item: T, weight: usize) -> bool {
        let mut st = lock(&self.state);
        while !st.closed && st.weight > 0 && st.weight + weight > self.cap {
            st.nwait += 1;
            st = self.space.wait(st).unwrap_or_else(|e| e.into_inner());
            st.nwait -= 1;
        }
        if st.closed || st.end.is_some() {
            return false;
        }
        let first = st.items.is_empty();
        let stamp = self.stamp();
        st.items.push_back((stamp, item, weight));
        st.weight += weight;
        drop(st);
        if first {
            self.ring();
        }
        true
    }

    /// Ends the input, with the error ERR that ended it.
    fn finish(&self, err: Option<io::Error>) {
        let mut st = lock(&self.state);
        if st.end.is_none() && !st.closed {
            let stamp = self.stamp();
            st.end = Some((stamp, err));
        }
        drop(st);
        self.ring();
    }

    /// Returns the stamp of the head, or None when nothing waits.
    fn head(&self) -> Option<u64> {
        let st = lock(&self.state);
        st.items
            .front()
            .map(|i| i.0)
            .or_else(|| st.end.as_ref().map(|e| e.0))
    }

    /// Takes the head, or returns None when nothing waits.  Taking the end
    /// closes the queue.  Taking an item wakes the fillers waiting for room.
    fn pop(&self) -> Option<Head<T>> {
        let mut st = lock(&self.state);
        if let Some((_, item, weight)) = st.items.pop_front() {
            st.weight -= weight;
            if st.nwait > 0 {
                self.space.notify_all();
            }
            return Some(Head::Item(item));
        }
        let (_, err) = st.end.take()?;
        st.closed = true;
        Some(Head::End(err))
    }

    /// Closes the queue: what waits is dropped, and a filler stops.
    fn close(&self) {
        let mut st = lock(&self.state);
        st.closed = true;
        st.items.clear();
        st.weight = 0;
        self.space.notify_all();
    }
}

/// One of the app's inputs as the loop sees it.
trait Source<A> {
    /// Starts what feeds the input, with the loop's bell SHARED.
    fn start(&mut self, shared: &Arc<Shared>) -> io::Result<()>;
    /// Returns the stamp of what waits at the head, or None when nothing does.
    fn head(&self) -> Option<u64>;
    /// Hands the head to the app's function for it.
    fn take(&mut self, app: &mut A, client: &mut Client);
    /// Stops feeding the input, as the loop ends.
    fn close(&mut self);
}

/// A function of the app that takes an item of an input.
type OnItem<A, T> = Box<dyn FnMut(&mut A, &mut Client, T) + Send>;

/// A function of the app that takes the end of a line input, with the error
/// that ended its reader.
type OnLinesEnd<A> = Box<dyn FnOnce(&mut A, &mut Client, Option<io::Error>) + Send>;

/// A function of the app that takes the end of a queue input.
type OnEnd<A> = Box<dyn FnOnce(&mut A, &mut Client) + Send>;

/// The lines of a reader, read on a thread of their own.
struct Lines<A> {
    reader: Option<Box<dyn BufRead + Send>>,
    queue: Arc<Queue<Vec<u8>>>,
    on_line: OnItem<A, Vec<u8>>,
    on_end: Option<OnLinesEnd<A>>,
}

impl<A> Source<A> for Lines<A> {
    fn start(&mut self, shared: &Arc<Shared>) -> io::Result<()> {
        self.queue.attach(shared);
        if let Some(reader) = self.reader.take() {
            let queue = self.queue.clone();
            thread::Builder::new()
                .name("x2-lines".into())
                .spawn(move || read_lines(reader, &queue))?;
        }
        Ok(())
    }

    fn head(&self) -> Option<u64> {
        self.queue.head()
    }

    fn take(&mut self, app: &mut A, client: &mut Client) {
        match self.queue.pop() {
            Some(Head::Item(line)) => (self.on_line)(app, client, line),
            Some(Head::End(err)) => {
                if let Some(f) = self.on_end.take() {
                    f(app, client, err);
                }
            }
            None => {}
        }
    }

    fn close(&mut self) {
        self.queue.close();
    }
}

/// Reads the lines of READER into QUEUE, each without its newline, and then
/// the end, with the error that ended the reader.  A last line with no newline
/// is a line too.  It stops once the loop closes the queue.
fn read_lines(mut reader: Box<dyn BufRead + Send>, queue: &Queue<Vec<u8>>) {
    loop {
        let mut line = Vec::new();
        match reader.read_until(b'\n', &mut line) {
            Ok(0) => break,
            Ok(n) => {
                if line.last() == Some(&b'\n') {
                    line.pop();
                }
                if !queue.push(line, n) {
                    return;
                }
            }
            Err(e) if e.kind() == io::ErrorKind::Interrupted => {}
            Err(e) => {
                queue.finish(Some(e));
                return;
            }
        }
    }
    queue.finish(None);
}

/// The values other threads feed an input through its [`Feed`].
struct Fed<A, T> {
    queue: Arc<Queue<T>>,
    on_item: OnItem<A, T>,
    on_end: Option<OnEnd<A>>,
}

impl<A, T> Source<A> for Fed<A, T> {
    fn start(&mut self, shared: &Arc<Shared>) -> io::Result<()> {
        self.queue.attach(shared);
        Ok(())
    }

    fn head(&self) -> Option<u64> {
        self.queue.head()
    }

    fn take(&mut self, app: &mut A, client: &mut Client) {
        match self.queue.pop() {
            Some(Head::Item(item)) => (self.on_item)(app, client, item),
            Some(Head::End(_)) => {
                if let Some(f) = self.on_end.take() {
                    f(app, client);
                }
            }
            None => {}
        }
    }

    fn close(&mut self) {
        self.queue.close();
    }
}

/// The sending end of an input that [`Input::queue`] made.  Any thread may
/// send it values, and a clone sends to the same input.  The input ends once
/// every Feed of it is dropped.
pub struct Feed<T> {
    inner: Arc<FeedEnd<T>>,
}

/// The queue every clone of a Feed sends to, which ends when the last clone
/// goes.
struct FeedEnd<T> {
    queue: Arc<Queue<T>>,
}

impl<T> Drop for FeedEnd<T> {
    fn drop(&mut self) {
        self.queue.finish(None);
    }
}

impl<T> Clone for Feed<T> {
    fn clone(&self) -> Feed<T> {
        Feed {
            inner: self.inner.clone(),
        }
    }
}

impl<T> Feed<T> {
    /// Queues ITEM for the loop, which hands it to the input's function after
    /// what was queued before it.  Returns false once the loop has ended,
    /// which drops ITEM.  It never waits.
    pub fn send(&self, item: T) -> bool {
        self.inner.queue.push(item, 0)
    }
}

/// One input the app registers with the loop: the lines of a reader, or a
/// queue other threads feed.  The loop hands each item to the app's function
/// for it, on the loop's thread, with the client, and then hands the handler
/// every event the function's requests caused, before it takes another input.
pub struct Input<A> {
    src: Box<dyn Source<A> + Send>,
    gate: Option<Gate<A>>,
}

/// A predicate on the app and the client that says whether the loop takes an
/// input's next item.
type Gate<A> = Box<dyn Fn(&A, &Client) -> bool + Send>;

impl<A: 'static> Input<A> {
    /// Returns the input of the lines of READER, which a thread of its own
    /// reads.  Each line, without its newline, goes to ON_LINE.  The end of
    /// READER goes to ON_END, with the error that ended it, if any.  A line
    /// thread stops reading while the loop holds 1 MB of its lines.
    pub fn lines<R, L, E>(reader: R, on_line: L, on_end: E) -> Input<A>
    where
        R: BufRead + Send + 'static,
        L: FnMut(&mut A, &mut Client, Vec<u8>) + Send + 'static,
        E: FnOnce(&mut A, &mut Client, Option<io::Error>) + Send + 'static,
    {
        Input {
            src: Box::new(Lines {
                reader: Some(Box::new(reader)),
                queue: Arc::new(Queue::new(LINES_MAX)),
                on_line: Box::new(on_line),
                on_end: Some(Box::new(on_end)),
            }),
            gate: None,
        }
    }

    /// Returns an input of values of T, and the [`Feed`] that sends them.
    /// Each value goes to ON_ITEM, and ON_END runs once every Feed is dropped
    /// and the values before have been taken.
    pub fn queue<T, F, E>(on_item: F, on_end: E) -> (Input<A>, Feed<T>)
    where
        T: Send + 'static,
        F: FnMut(&mut A, &mut Client, T) + Send + 'static,
        E: FnOnce(&mut A, &mut Client) + Send + 'static,
    {
        let queue = Arc::new(Queue::new(usize::MAX));
        let input = Input {
            src: Box::new(Fed {
                queue: queue.clone(),
                on_item: Box::new(on_item),
                on_end: Some(Box::new(on_end)),
            }),
            gate: None,
        };
        let feed = Feed {
            inner: Arc::new(FeedEnd { queue }),
        };
        (input, feed)
    }

    /// Returns the input that calls ON_TICK every PERIOD, as Go's `x2.Chan` on
    /// a `time.Ticker` does.  A thread of its own sleeps PERIOD between ticks,
    /// and holds a tick while the loop has not taken the last one, so a busy
    /// loop takes one late tick rather than a backlog.  The thread ends with
    /// the loop.
    pub fn every<F>(period: Duration, mut on_tick: F) -> Input<A>
    where
        F: FnMut(&mut A, &mut Client) + Send + 'static,
    {
        let queue = Arc::new(Queue::new(1));
        let feed = queue.clone();
        thread::spawn(move || {
            thread::sleep(period);
            while feed.push((), 1) {
                thread::sleep(period);
            }
        });
        Input {
            src: Box::new(Fed {
                queue,
                on_item: Box::new(move |app: &mut A, client: &mut Client, ()| on_tick(app, client)),
                on_end: None,
            }),
            gate: None,
        }
    }

    /// Returns the input that the loop takes from only while GATE answers
    /// true, its end included.  The loop asks again after every input it takes,
    /// at every tick, and whenever the connection's writer writes, so a gate on
    /// [`Client::queued`] opens as the connection drains.  A thread that feeds
    /// a closed input waits once its queue is full.
    pub fn gate<G>(self, gate: G) -> Input<A>
    where
        G: Fn(&A, &Client) -> bool + Send + 'static,
    {
        Input {
            src: self.src,
            gate: Some(Box::new(gate)),
        }
    }
}

/// The writing side of a connection: the bytes the writer thread has not
/// taken yet, and the error that ended the writes.
struct Tx {
    state: Mutex<TxState>,
    cv: Condvar,
}

struct TxState {
    buf: Vec<u8>,
    closed: bool,
    err: Option<io::Error>,
}

impl Tx {
    /// Appends the bytes of OUT for the writer, emptying OUT, and returns the
    /// bytes dropped because the connection was closed.  The writer waits only
    /// on an empty buffer, so only bytes that find it empty wake the writer.
    fn push(&self, out: &mut Vec<u8>) -> usize {
        let mut st = lock(&self.state);
        if st.closed {
            let n = out.len();
            out.clear();
            return n;
        }
        if st.buf.is_empty() {
            std::mem::swap(&mut st.buf, out);
            drop(st);
            self.cv.notify_one();
        } else {
            st.buf.extend_from_slice(out);
            out.clear();
        }
        0
    }

    /// Closes the writing side, and returns the bytes it dropped.
    fn close(&self) -> usize {
        let mut st = lock(&self.state);
        st.closed = true;
        let n = st.buf.len();
        st.buf.clear();
        drop(st);
        self.cv.notify_all();
        n
    }
}

/// The connection the loop holds: the gateway address it dialed, its link,
/// the bytes its reader thread queued, and its writer's side.
struct Conn {
    addr: String,
    link: Arc<Link>,
    rx: Arc<Queue<Vec<u8>>>,
    tx: Arc<Tx>,
}

/// The loop's last transport failure: the gateway address, the socket's error
/// text, empty when the gateway closed the connection or the client hung it
/// up, and whether it failed as a dial.
pub(crate) struct Failure {
    pub(crate) addr: String,
    pub(crate) error: String,
    pub(crate) dial: bool,
}

/// Reads LINK into RX until it ends, and then ends RX with the error that
/// ended the reads.  It stops once the loop closes RX.
fn read_loop(link: Arc<Link>, rx: Arc<Queue<Vec<u8>>>) {
    let mut buf = vec![0u8; CHUNK];
    loop {
        match link.read(&mut buf) {
            Ok(0) => break,
            Ok(n) => {
                if !rx.push(buf[..n].to_vec(), n) {
                    return;
                }
            }
            Err(e)
                if matches!(
                    e.kind(),
                    io::ErrorKind::WouldBlock
                        | io::ErrorKind::TimedOut
                        | io::ErrorKind::Interrupted
                ) =>
            {
                if lock(&rx.state).closed {
                    return;
                }
            }
            Err(e) => {
                rx.finish(Some(e));
                return;
            }
        }
    }
    rx.finish(None);
}

/// Writes what the loop hands TX to LINK, and takes each write off UNSENT,
/// ringing SHARED's bell after it.  A write that fails keeps its error in TX
/// and shuts the link down, and the reader thread then ends its bytes, which
/// the loop reports lost.  It stops once the loop closes TX.
fn write_loop(link: Arc<Link>, tx: Arc<Tx>, unsent: Arc<AtomicUsize>, shared: Arc<Shared>) {
    let mut buf = Vec::new();
    loop {
        {
            let mut st = lock(&tx.state);
            while st.buf.is_empty() && !st.closed {
                st = tx.cv.wait(st).unwrap_or_else(|e| e.into_inner());
            }
            if st.buf.is_empty() {
                return;
            }
            std::mem::swap(&mut st.buf, &mut buf);
        }
        let wrote = link.write_all(&buf);
        unsent.fetch_sub(buf.len(), Ordering::Relaxed);
        buf.clear();
        shared.ring();
        if let Err(e) = wrote {
            lock(&tx.state).err = Some(e);
            link.shutdown();
            return;
        }
    }
}

/// Returns the type word of the frame at the head of BUF.
fn frame_type(buf: &[u8]) -> u32 {
    u32::from_le_bytes([buf[0], buf[1], buf[2], buf[3]])
}

/// Returns the length word of the frame at the head of BUF.
fn frame_length(buf: &[u8]) -> usize {
    u32::from_le_bytes([buf[4], buf[5], buf[6], buf[7]]) as usize
}

/// Returns true when the head of BUF is a header the loop refuses, a length
/// no frame has or a type no gateway sends.
fn bad_header(buf: &[u8]) -> bool {
    let n = frame_length(buf);
    let typ = frame_type(buf);
    !(8..=FRAME_MAX).contains(&n) || (UA_BEG..UA_END).contains(&typ)
}

/// Returns true when BUF holds a whole frame at its head, or a header the loop
/// refuses.
fn frame_ready(buf: &[u8]) -> bool {
    buf.len() >= 8 && (bad_header(buf) || buf.len() >= frame_length(buf))
}

/// What a turn of the loop found.
pub(crate) enum Turn {
    /// It handled an input.
    Busy,
    /// Nothing waits; the loop sleeps until the bell rings or this time passes.
    Idle(Duration),
    /// The x2cli library ended, and the handler took its last event.
    Over,
}

/// A dial's result, under the number of the dial it answers.
type DialResult = (u64, Result<Link, String>);

/// The loop's state: the app, the client, the inputs, and the transport.
pub(crate) struct Loop<'a, A> {
    app: &'a mut A,
    client: Client,
    inputs: Vec<Input<A>>,
    pub(crate) shared: Arc<Shared>,
    target: Arc<Target>,
    /// The gateway of the rotation the next dial reaches.
    next_gw: usize,
    /// The number of the dial in flight, raised by every dial and every
    /// hangup, so the late result of a dial that was hung up is dropped.
    dialno: u64,
    /// The results of the dial threads, which the loop takes.
    dials: Arc<Mutex<Vec<DialResult>>>,
    conn: Option<Conn>,
    /// The gateway address of the dial in flight.
    dial_addr: Option<String>,
    /// The connection's bytes the loop took, from POS on not yet framed, and
    /// the stamp of the last chunk among them.
    rx: Vec<u8>,
    pos: usize,
    rx_stamp: u64,
    /// The last failed dial or connection, whose facts the events about it
    /// carry.
    failure: Option<Failure>,
    next_tick: Instant,
    /// The reason of the x2cli library's end, once the handler took it.
    end_reason: Option<Reason>,
}

impl<'a, A: Handler> Loop<'a, A> {
    /// Returns a loop that runs APP and INPUTS with the x2cli library that
    /// OPTS configure, with the x2cli library started.
    pub(crate) fn new(
        opts: &Options,
        app: &'a mut A,
        mut inputs: Vec<Input<A>>,
    ) -> Result<Loop<'a, A>, Error> {
        let (target, proc_id) = Target::of(opts).map_err(Error::Io)?;
        let cfg = Config {
            proc_id,
            ngw: target.ngw() as u32,
            hb: opts.hb,
            hbtimeout: opts.hbtimeout,
            pubcredit: opts.pubcredit,
            conn_max_retry: opts.conn_max_retry,
            conn_backoff: opts.conn_backoff.as_nanos() as u64,
            conn_timeout: opts.conn_timeout.map_or(0, |d| d.as_nanos() as u64),
            fsid: opts.fsid,
            token: opts.token.clone().unwrap_or_default().into_bytes(),
            env: opts.env.clone().into_bytes(),
        };
        let shared = Arc::new(Shared::new());
        for input in &mut inputs {
            input.src.start(&shared).map_err(Error::Io)?;
        }
        let mut ret = Loop {
            app,
            client: Client::new(X2cli::new(cfg), proc_id),
            inputs,
            shared,
            target: Arc::new(target),
            next_gw: 0,
            dialno: 0,
            dials: Arc::new(Mutex::new(Vec::new())),
            conn: None,
            dial_addr: None,
            rx: Vec::new(),
            pos: 0,
            rx_stamp: 0,
            failure: None,
            next_tick: Instant::now() + TICK,
            end_reason: None,
        };
        // the clock starts before the first dial, so the publishes of the
        // first second carry a time
        ret.client.cli.tick(now_ns());
        ret.after_call();
        let _ = ret.client.cli.start();
        ret.after_call();
        Ok(ret)
    }

    /// Takes what the last call of the x2cli library produced, acts on its
    /// orders, and hands the app every event.
    fn after_call(&mut self) {
        self.client.absorb();
        self.act();
        self.dispatch();
    }

    /// Acts on the orders the client holds: a hangup drops the connection or
    /// the dial in flight, and a dial starts one.  The x2cli library hangs up
    /// a dial in flight for its deadline, so that dial failed with a timeout.
    fn act(&mut self) {
        if std::mem::take(&mut self.client.hangup) {
            if self.conn.is_none()
                && let Some(addr) = self.dial_addr.take()
            {
                self.failure = Some(Failure {
                    addr,
                    error: timeout_text(),
                    dial: true,
                });
            }
            self.drop_conn(None);
            self.dialno += 1;
        }
        if std::mem::take(&mut self.client.dial) {
            self.dial();
        }
    }

    /// Hands the app's handler every event the client holds, in order, and
    /// acts on the orders each handler call leaves.  The events that a
    /// handler's requests cause come after the ones that wait already.  Each
    /// event carries the transport's facts: the address of the connection up,
    /// else of the one that failed last, and the error of the last failure.
    fn dispatch(&mut self) {
        loop {
            let mut batch = std::mem::take(&mut self.client.events);
            if batch.is_empty() {
                self.client.events = batch;
                return;
            }
            let mut pos = 0;
            while pos + 8 <= batch.len() {
                let n = frame_length(&batch[pos..]);
                let addr = match (&self.conn, &self.failure) {
                    (Some(c), _) => c.addr.as_str(),
                    (None, Some(f)) => f.addr.as_str(),
                    (None, None) => "",
                };
                let error = self.failure.as_ref().map_or("", |f| f.error.as_str());
                if let Some(ev) = Event::decode(&batch[pos..pos + n], addr, error) {
                    if let Event::Ended(m) = ev {
                        self.end_reason = Some(m.reason);
                    }
                    self.app.event(&mut self.client, ev);
                    self.client.absorb();
                    self.act();
                }
                pos += n;
            }
            batch.clear();
            if self.client.events.is_empty() {
                self.client.events = batch;
            }
        }
    }

    /// Starts a dial of the next gateway of the rotation, on a thread of its
    /// own, whose result the loop takes as an input.
    fn dial(&mut self) {
        self.dialno += 1;
        let (n, gw) = (self.dialno, self.next_gw);
        self.dial_addr = Some(self.target.addr(gw).to_string());
        self.next_gw = (self.next_gw + 1) % self.target.ngw().max(1);
        let (target, dials, shared) =
            (self.target.clone(), self.dials.clone(), self.shared.clone());
        let spawned = thread::Builder::new()
            .name("x2-dial".into())
            .spawn(move || {
                let ret = target.dial(gw);
                lock(&dials).push((n, ret));
                shared.ring();
            });
        if let Err(e) = spawned {
            lock(&self.dials).push((n, Err(e.to_string())));
        }
    }

    /// Returns the result of the dial in flight, once it came, and drops the
    /// results of dials that were hung up.
    fn take_dial(&mut self) -> Option<Result<Link, String>> {
        let mut dials = lock(&self.dials);
        let mut ret = None;
        for (n, res) in dials.drain(..) {
            if n == self.dialno && ret.is_none() {
                ret = Some(res);
            } else if let Ok(link) = res {
                link.shutdown();
            }
        }
        ret
    }

    /// Takes the result RES of the dial in flight: a link starts its reader
    /// and writer threads and becomes the connection, and the x2cli library
    /// hears how the dial went.
    fn dialed(&mut self, res: Result<Link, String>) {
        let addr = self.dial_addr.take().unwrap_or_default();
        let conn = res.and_then(|link| {
            self.start_conn(addr.clone(), link)
                .map_err(|e| err_text(&e))
        });
        match conn {
            Ok(conn) => {
                self.conn = Some(conn);
                self.client.cli.dialed(true);
            }
            Err(error) => {
                self.failure = Some(Failure {
                    addr,
                    error,
                    dial: true,
                });
                self.client.cli.dialed(false);
            }
        }
        self.after_call();
    }

    /// Returns the connection of LINK, dialed to ADDR, with its reader and
    /// writer threads running.
    fn start_conn(&self, addr: String, link: Link) -> io::Result<Conn> {
        let link = Arc::new(link);
        let rx = Arc::new(Queue::new(RX_MAX));
        rx.attach(&self.shared);
        let tx = Arc::new(Tx {
            state: Mutex::new(TxState {
                buf: Vec::new(),
                closed: false,
                err: None,
            }),
            cv: Condvar::new(),
        });
        let reader = {
            let (link, rx) = (link.clone(), rx.clone());
            thread::Builder::new()
                .name("x2-read".into())
                .spawn(move || read_loop(link, rx))
        };
        let writer = reader.and_then(|_| {
            let (link, tx) = (link.clone(), tx.clone());
            let (unsent, shared) = (self.client.unsent.clone(), self.shared.clone());
            thread::Builder::new()
                .name("x2-write".into())
                .spawn(move || write_loop(link, tx, unsent, shared))
        });
        if let Err(e) = writer {
            link.shutdown();
            rx.close();
            return Err(e);
        }
        Ok(Conn { addr, link, rx, tx })
    }

    /// Drops the connection, which ended with the read error ERR, or the
    /// writer's error, and with neither when the gateway closed it or the
    /// client hung it up.  Its link is shut down, its threads stop, its bytes
    /// not yet written or framed are dropped, and it is the last failure.
    fn drop_conn(&mut self, err: Option<io::Error>) {
        if let Some(c) = self.conn.take() {
            c.link.shutdown();
            c.rx.close();
            let dropped = c.tx.close();
            self.client.unsent.fetch_sub(dropped, Ordering::Relaxed);
            let err = err.or_else(|| lock(&c.tx.state).err.take());
            self.failure = Some(Failure {
                addr: c.addr,
                error: err.map_or(String::new(), |e| err_text(&e)),
                dial: false,
            });
        }
        self.rx.clear();
        self.pos = 0;
    }

    /// Hands the writer the frames the client holds for the gateway.
    fn flush(&mut self) {
        if self.client.out.is_empty() {
            return;
        }
        match &self.conn {
            Some(c) => {
                let n = self.client.out.len();
                self.client.unsent.fetch_add(n, Ordering::Relaxed);
                let dropped = c.tx.push(&mut self.client.out);
                self.client.unsent.fetch_sub(dropped, Ordering::Relaxed);
            }
            None => self.client.out.clear(),
        }
    }

    /// Returns the stamp of the connection's next input: a frame the loop
    /// holds, or what the reader queued.  None while the app holds the input
    /// (ReadPause), or with no connection.
    fn conn_head(&self) -> Option<u64> {
        let conn = self.conn.as_ref()?;
        if self.client.cli.read_paused() {
            return None;
        }
        if frame_ready(&self.rx[self.pos..]) {
            return Some(self.rx_stamp);
        }
        conn.rx.head()
    }

    /// Takes the connection's next input: the frame at the head of the bytes
    /// the loop holds, after the next chunk the reader queued when they hold
    /// no whole frame.  The end of the reader's bytes is a lost connection,
    /// and a header the loop refuses a bad frame, which drops the connection.
    fn read_conn(&mut self) {
        if !frame_ready(&self.rx[self.pos..]) {
            let Some(conn) = &self.conn else {
                return;
            };
            let stamp = conn.rx.head().unwrap_or(0);
            match conn.rx.pop() {
                // with every byte framed, the chunk's buffer becomes the
                // bytes the loop holds
                Some(Head::Item(bytes)) if self.pos == self.rx.len() => {
                    self.rx = bytes;
                    self.pos = 0;
                    self.rx_stamp = stamp;
                }
                Some(Head::Item(bytes)) => {
                    self.rx.drain(..self.pos);
                    self.pos = 0;
                    self.rx.extend_from_slice(&bytes);
                    self.rx_stamp = stamp;
                }
                Some(Head::End(err)) => {
                    self.drop_conn(err);
                    self.client.cli.lost();
                    self.after_call();
                    return;
                }
                None => return,
            }
            if !frame_ready(&self.rx[self.pos..]) {
                return;
            }
        }
        if bad_header(&self.rx[self.pos..]) {
            self.drop_conn(None);
            self.client.cli.bad_frame();
            self.after_call();
            return;
        }
        let (beg, end) = (self.pos, self.pos + frame_length(&self.rx[self.pos..]));
        self.pos = end;
        self.client.cli.gateway(&self.rx[beg..end]);
        self.after_call();
    }

    /// Runs one turn: the tick when it is due, the end of a dial, or the input
    /// that arrived first among the connection and the app's inputs whose gate
    /// is open.  Every turn that handles an input hands the app the events it
    /// caused before it returns.
    pub(crate) fn turn(&mut self) -> Turn {
        if self.client.ended() {
            return Turn::Over;
        }
        let now = Instant::now();
        let ret = if now >= self.next_tick {
            self.next_tick = now + TICK;
            self.client.cli.tick(now_ns());
            self.after_call();
            Turn::Busy
        } else if let Some(res) = self.take_dial() {
            self.dialed(res);
            Turn::Busy
        } else {
            // the connection is input usize::MAX
            let mut best: Option<(u64, usize)> = self.conn_head().map(|s| (s, usize::MAX));
            for (k, input) in self.inputs.iter().enumerate() {
                let Some(stamp) = input.src.head() else {
                    continue;
                };
                let first = best.is_none_or(|(b, _)| stamp < b);
                if first
                    && input
                        .gate
                        .as_ref()
                        .is_none_or(|g| g(self.app, &self.client))
                {
                    best = Some((stamp, k));
                }
            }
            match best {
                None => Turn::Idle(self.next_tick.saturating_duration_since(now)),
                Some((_, usize::MAX)) => {
                    self.read_conn();
                    Turn::Busy
                }
                Some((_, k)) => {
                    self.inputs[k].src.take(self.app, &mut self.client);
                    self.after_call();
                    Turn::Busy
                }
            }
        };
        self.flush();
        if self.client.ended() {
            return Turn::Over;
        }
        ret
    }

    /// Waits until the bell rings or TIMEOUT passes.
    pub(crate) fn wait(&self, timeout: Duration) {
        self.shared.wait(timeout);
    }

    /// Returns what the run returns: the app's failure, Ok when the app left,
    /// and the end reason otherwise.
    pub(crate) fn result(&mut self) -> Result<(), Error> {
        if let Some(e) = self.client.failure.take() {
            return Err(e);
        }
        match self.end_reason {
            None | Some(Reason::Success) => Ok(()),
            Some(reason) => Err(Error::ended(
                reason,
                self.failure.take(),
                self.client.cli.mismatch(),
            )),
        }
    }
}

impl<A> Drop for Loop<'_, A> {
    /// Stops every thread the loop started that it can stop: the connection's,
    /// the dial's once it ends, and every line thread at its next line.
    fn drop(&mut self) {
        if let Some(c) = self.conn.take() {
            c.link.shutdown();
            c.rx.close();
            c.tx.close();
        }
        self.dialno += 1;
        for input in &mut self.inputs {
            input.src.close();
        }
    }
}

/// Runs the loop on the calling thread: starts the x2cli library with the
/// options OPTS, and then takes the connection's frames, the timer and the
/// app's INPUTS in the order they arrive, handing APP every event, until the
/// x2cli library ends.  Returns Ok when the app left ([`Client::leave`]), the
/// error the app ended the run with ([`Client::fail`]), or the reason the
/// x2cli library ended for.  Fails at once for options that name no gateway, a
/// bad `-proc:` spec, or a thread the system will not start.
pub fn run<A: Handler>(opts: &Options, app: &mut A, inputs: Vec<Input<A>>) -> Result<(), Error> {
    let mut lp = Loop::new(opts, app, inputs)?;
    loop {
        match lp.turn() {
            Turn::Busy => {}
            Turn::Idle(t) => lp.wait(t),
            Turn::Over => return lp.result(),
        }
    }
}
