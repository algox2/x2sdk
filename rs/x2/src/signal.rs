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
// Source: rs/x2/src/signal.rs
//

//! Signals that end a run, as a C++ tool's handler asks its main loop to end.
//! [`watch`] calls a function each time one of its signals arrives, until the
//! returned [`SignalWatch`] drops.  The handler writes the signal's number to a
//! socket, which is all a handler may safely do, and one thread per process
//! reads the socket and calls each watch of that signal.  The first watch of a
//! signal installs the handler, and the last one to drop puts back the handler
//! it found.

use std::ffi::c_int;
use std::io::{self, Read};
use std::os::fd::IntoRawFd;
use std::os::unix::net::UnixStream;
use std::sync::atomic::{AtomicI32, Ordering};
use std::sync::{Mutex, MutexGuard};

pub const SIGINT: c_int = 2;
pub const SIGTERM: c_int = 15;
#[cfg(target_os = "macos")]
pub const SIGUSR1: c_int = 30;
#[cfg(not(target_os = "macos"))]
pub const SIGUSR1: c_int = 10;

unsafe extern "C" {
    fn signal(sig: c_int, handler: usize) -> usize;
    fn write(fd: c_int, buf: *const u8, n: usize) -> isize;
}

/// The socket the handler writes to, -1 until the first watch makes it.
static SIGNAL_FD: AtomicI32 = AtomicI32::new(-1);

/// A function that each of SIGS calls.
struct Watcher {
    id: u64,
    sigs: Vec<c_int>,
    on: Box<dyn Fn() + Send>,
}

/// The watches of the process, and the handler each watched signal replaced.
struct Table {
    next_id: u64,
    watchers: Vec<Watcher>,
    old: Vec<(c_int, usize)>,
}

static TABLE: Mutex<Table> = Mutex::new(Table {
    next_id: 0,
    watchers: Vec::new(),
    old: Vec::new(),
});

/// Returns the table, also after a thread panicked holding it.
fn table() -> MutexGuard<'static, Table> {
    TABLE.lock().unwrap_or_else(|e| e.into_inner())
}

extern "C" fn on_signal(sig: c_int) {
    let fd = SIGNAL_FD.load(Ordering::SeqCst);
    if fd >= 0 {
        let b = sig as u8;
        // SAFETY: write is async-signal-safe, and the byte outlives the call
        unsafe { write(fd, &b, 1) };
    }
}

/// Makes the socket, and the thread that hands each signal to its watches for
/// the life of the process.
fn start_thread() -> io::Result<()> {
    let (mut rd, wr) = UnixStream::pair()?;
    std::thread::spawn(move || {
        let mut b = [0u8; 1];
        while rd.read(&mut b).is_ok_and(|n| n > 0) {
            let sig = c_int::from(b[0]);
            table()
                .watchers
                .iter()
                .filter(|w| w.sigs.contains(&sig))
                .for_each(|w| (w.on)());
        }
    });
    SIGNAL_FD.store(wr.into_raw_fd(), Ordering::SeqCst);
    Ok(())
}

/// One watch of signals; dropping it ends the watch.
pub struct SignalWatch {
    id: u64,
}

/// Calls ON, on the signal thread, each time one of SIGS arrives, until the
/// returned watch drops.  ON must not block: it hands the signal to a loop,
/// through a [`crate::Feed`] for example.
pub fn watch(sigs: &[c_int], on: impl Fn() + Send + 'static) -> io::Result<SignalWatch> {
    let mut t = table();
    if SIGNAL_FD.load(Ordering::SeqCst) < 0 {
        start_thread()?;
    }
    for &sig in sigs {
        if !t.old.iter().any(|(s, _)| *s == sig) {
            let handler = on_signal as extern "C" fn(c_int) as usize;
            // SAFETY: on_signal reads an atomic and calls write alone
            let old = unsafe { signal(sig, handler) };
            t.old.push((sig, old));
        }
    }
    let id = t.next_id;
    t.next_id += 1;
    t.watchers.push(Watcher {
        id,
        sigs: sigs.to_vec(),
        on: Box::new(on),
    });
    Ok(SignalWatch { id })
}

impl Drop for SignalWatch {
    /// Ends the watch, and puts back the handler of each signal no other
    /// watch holds.
    fn drop(&mut self) {
        let mut t = table();
        t.watchers.retain(|w| w.id != self.id);
        let Table { watchers, old, .. } = &mut *t;
        old.retain(|(sig, handler)| {
            let held = watchers.iter().any(|w| w.sigs.contains(sig));
            if !held {
                // SAFETY: HANDLER is what signal returned for SIG at its first watch
                unsafe { signal(*sig, *handler) };
            }
            held
        });
    }
}
