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
// Target: rslib_ams (custom) -- The Rust port of lib_ams: the ring pair of a native-api userproc
// Source: rs/lib_ams/src/shm.rs
//

//! The shared-memory pair a native-api userproc speaks to its gateway over.
//!
//! x2sup launches the child with `-proc:id:<procid>,prefix:<prefix>,in:<grp>,out:<grp>`
//! after creating two lib_ams rings in the segment directory and registering the child on
//! them: the child reads the `in` ring, which its gateway writes, and writes the
//! `out` ring, which its gateway reads.  The frames on the rings are the client
//! protocol's frames, the same bytes a TCP connection carries, one frame per ring
//! message, so everything above the transport is shared with TCP.
//!
//! A ring file is a control area and a body.  The control area opens with the
//! header (`ams.Shmhdr`), followed by `max_shmember` reader slots
//! (`ams.Shmember`) and then the ring's channels.  amc generates the layout of
//! each from the schema, the same layout C++ is held to.  Messages sit in the
//! body at `datastart + (offset & mask)`,
//! each beginning with its u32 type and u32 length, and offsets advance to the
//! next multiple of 64.  A message never wraps: the body is followed by one
//! maximum message of overflow room.  The writer publishes a message by raising
//! the header's write offset; a reader consumes it by raising its slot's offset.
//!
//! This side speaks both halves of lib_ams's signaled mode.  After a write it
//! wakes every reader that parked on the ring, and after a read it wakes a writer
//! that parked for want of room once half the ring has drained.  A wakeup is one
//! byte written to the FIFO of the parked endpoint, which lib_ams keeps in the
//! instance's wake directory beside the rings: `<prefix>.wake/<grp>.w` for a
//! ring's writer and `<prefix>.wake/<grp>.<slot>` for a reader slot.
//!
//! And it parks the same way.  A ring whose header says signaled was made by a
//! process that sleeps between events, and its peers wake whoever parked on it.
//! On such a ring this side, finding no message to read or no room to write,
//! raises its sleeping flag, re-checks the ring under a full fence, and then
//! waits on its endpoint's FIFO.  The handshake is Dekker-shaped -- store my
//! flag, load the peer's offset, while the peer stores its offset and loads my
//! flag -- and without the fence both sides can miss and the wakeup is lost.  A
//! ring that is not signaled has a peer that never wakes anyone, since it polls;
//! there this side polls too, and spins as a lib_ams process in poll mode does.
//! It never sleeps or yields between looks.  A message that lands during a sleep
//! waits out the rest of it, and on a busy host a yield hands the core to another
//! process for a whole scheduler slice.

use std::fs::{DirBuilder, File, OpenOptions};
use std::io::{self, Read, Write};
use std::os::unix::fs::{DirBuilderExt, FileTypeExt, MetadataExt, OpenOptionsExt};
use std::path::Path;
use std::sync::atomic::{AtomicBool, AtomicU8, AtomicU32, AtomicU64, Ordering, fence};
use std::sync::{Mutex, OnceLock};
use std::time::{Duration, Instant};

use x2gen::ams::{GrpmemberId, ProcId, Proctype, Shmember, Shmhdr};
/// The open flags a wake FIFO is opened with, beside read and write: a write to
/// a full FIFO returns at once, and a link in place of the FIFO is refused.
#[cfg(target_os = "macos")]
const O_NONBLOCK_NOFOLLOW: i32 = 0x0004 | 0x0100;
#[cfg(all(
    not(target_os = "macos"),
    any(target_arch = "aarch64", target_arch = "arm")
))]
const O_NONBLOCK_NOFOLLOW: i32 = 0o4000 | 0o100000;
#[cfg(all(
    not(target_os = "macos"),
    any(target_arch = "x86_64", target_arch = "x86", target_arch = "riscv64")
))]
const O_NONBLOCK_NOFOLLOW: i32 = 0o4000 | 0o400000;
// Other Linux architectures number the flags differently: O_NOFOLLOW's value
// above is O_DIRECT on powerpc, and mips has its own O_NONBLOCK.
#[cfg(all(
    not(target_os = "macos"),
    not(any(
        target_arch = "aarch64",
        target_arch = "arm",
        target_arch = "x86_64",
        target_arch = "x86",
        target_arch = "riscv64"
    ))
))]
compile_error!("O_NONBLOCK_NOFOLLOW: add the open flag values of this architecture");

/// The system calls this transport makes, each behind a safe function.  The
/// crate links no libc binding, so the declarations, and the C types that differ
/// between platforms, are spelled out here.  Nothing outside this module calls
/// into C.
mod sys {
    use std::ffi::{CString, c_char};
    use std::fs::File;
    use std::io;
    use std::os::fd::{AsFd, AsRawFd};
    use std::time::Duration;

    unsafe extern "C" {
        fn mmap(addr: *mut u8, len: usize, prot: i32, flags: i32, fd: i32, off: OffT) -> *mut u8;
        fn munmap(addr: *mut u8, len: usize) -> i32;
        fn flock(fd: i32, op: i32) -> i32;
        fn getpid() -> i32;
        fn geteuid() -> u32;
        #[link_name = "mkfifo"]
        fn c_mkfifo(path: *const c_char, mode: ModeT) -> i32;
        fn poll(fds: *mut PollFd, nfds: NfdsT, timeout: i32) -> i32;
    }
    #[cfg(target_os = "macos")]
    type ModeT = u16;
    #[cfg(not(target_os = "macos"))]
    type ModeT = u32;
    // nfds_t is an unsigned int on macOS and glibc's unsigned long on Linux,
    // and off_t is 64 bits on macOS and a long on Linux without large-file
    // symbols, so the 32-bit targets get 32-bit arguments
    #[cfg(target_os = "macos")]
    type NfdsT = std::ffi::c_uint;
    #[cfg(not(target_os = "macos"))]
    type NfdsT = std::ffi::c_ulong;
    #[cfg(target_os = "macos")]
    type OffT = i64;
    #[cfg(not(target_os = "macos"))]
    type OffT = std::ffi::c_long;
    #[repr(C)]
    struct PollFd {
        fd: i32,
        events: i16,
        revents: i16,
    }
    const POLLIN: i16 = 1;
    const PROT_READ_WRITE: i32 = 3;
    const MAP_SHARED: i32 = 1;
    const LOCK_EX_NB: i32 = 2 | 4;

    /// A shared, read-write mapping of the start of a file, unmapped when
    /// dropped.  It hands out addresses only inside itself.
    pub(super) struct Mapping {
        base: *mut u8,
        len: usize,
    }

    // SAFETY: the mapping is memory with no tie to the thread that made it.
    // What is read or written through it, and when, the ring protocol decides.
    unsafe impl Send for Mapping {}

    impl Mapping {
        /// Maps the first LEN bytes of FILE.
        pub(super) fn new(file: &File, len: usize) -> io::Result<Mapping> {
            // SAFETY: a null hint lets the kernel place the mapping, FILE's
            // descriptor is open for the call, and the result is checked
            // before it is used
            let base = unsafe {
                mmap(
                    std::ptr::null_mut(),
                    len,
                    PROT_READ_WRITE,
                    MAP_SHARED,
                    file.as_raw_fd(),
                    0,
                )
            };
            if base as isize == -1 {
                return Err(io::Error::last_os_error());
            }
            Ok(Mapping { base, len })
        }

        /// Returns the address of byte OFF, which must have N bytes of the
        /// mapping from it.  Panics when it does not: a ring offset past the
        /// mapping is a corrupt ring, and stopping is the one safe answer.
        pub(super) fn at(&self, off: usize, n: usize) -> *mut u8 {
            assert!(
                off.checked_add(n).is_some_and(|end| end <= self.len),
                "ring access of {n} bytes at {off} is outside the {} byte mapping",
                self.len
            );
            // SAFETY: OFF lies inside the mapping, checked above
            unsafe { self.base.add(off) }
        }
    }

    impl Drop for Mapping {
        fn drop(&mut self) {
            // SAFETY: base and len are what mmap returned, and every reference
            // into the mapping borrows its owner, so none outlives this
            unsafe { munmap(self.base, self.len) };
        }
    }

    /// Takes FILE's exclusive lock without waiting, refused when another open
    /// of the file holds it.
    pub(super) fn lock_exclusive(file: &File) -> io::Result<()> {
        // SAFETY: flock reads only the descriptor, which is open for the call
        if unsafe { flock(file.as_raw_fd(), LOCK_EX_NB) } != 0 {
            return Err(io::Error::last_os_error());
        }
        Ok(())
    }

    /// Returns this process's pid as its own pid namespace numbers it.
    pub(super) fn pid() -> i32 {
        // SAFETY: getpid takes nothing and cannot fail
        unsafe { getpid() }
    }

    /// Returns this process's effective uid.
    pub(super) fn euid() -> u32 {
        // SAFETY: geteuid takes nothing and cannot fail
        unsafe { geteuid() }
    }

    /// Makes a FIFO at PATH with permission bits MODE.  A file already at PATH
    /// is AlreadyExists, and a PATH holding a NUL is InvalidInput.
    pub(super) fn mkfifo(path: &str, mode: u32) -> io::Result<()> {
        let path =
            CString::new(path).map_err(|e| io::Error::new(io::ErrorKind::InvalidInput, e))?;
        // SAFETY: path is NUL-terminated and outlives the call
        if unsafe { c_mkfifo(path.as_ptr(), mode as ModeT) } != 0 {
            return Err(io::Error::last_os_error());
        }
        Ok(())
    }

    /// Waits up to TIMEOUT, rounded up to a whole millisecond, for FD to have
    /// something to read, and returns true when it does.  A signal that cuts the wait short reads as nothing yet.
    pub(super) fn poll_readable(fd: &impl AsFd, timeout: Duration) -> io::Result<bool> {
        let mut pfd = PollFd {
            fd: fd.as_fd().as_raw_fd(),
            events: POLLIN,
            revents: 0,
        };
        // poll counts whole milliseconds, so a wait shorter than one rounds
        // up: rounded down it would return at once and the caller would spin
        let ms = timeout.as_micros().div_ceil(1000).min(i32::MAX as u128) as i32;
        // SAFETY: pfd is one pollfd that outlives the call, and nfds says one
        let n = unsafe { poll(&mut pfd, 1, ms) };
        if n < 0 {
            let e = io::Error::last_os_error();
            return match e.kind() {
                io::ErrorKind::Interrupted => Ok(false),
                _ => Err(e),
            };
        }
        Ok(n > 0)
    }
}

/// How long a read waits for a message before it gives up, so its caller can
/// look at whether the pair closed.
const POLL: Duration = Duration::from_millis(100);

/// A ring mapped into this process.  Its accessors are the only way to the
/// mapping, and each one checks that what it touches lies inside it.
struct Ring {
    file: File,
    map: sys::Mapping,
    mask: u64,
    maxmsg: usize,
    datastart: usize,
}

impl Ring {
    /// Maps the ring file at PATH, refused when it is not a lib_ams ring.
    fn open(path: &str) -> io::Result<Ring> {
        let file = OpenOptions::new().read(true).write(true).open(path)?;
        let len = file.metadata()?.len() as usize;
        if len < Shmhdr::Sizeof {
            return Err(io::Error::new(
                io::ErrorKind::InvalidData,
                format!("{path}: too short for a ring"),
            ));
        }
        let map = sys::Mapping::new(&file, len)?;
        let mut ring = Ring {
            file,
            map,
            mask: 0,
            maxmsg: 0,
            datastart: 0,
        };
        if ring.u32_at(Shmhdr::Off_magic).load(Ordering::SeqCst) != Shmhdr::default().magic {
            return Err(io::Error::new(
                io::ErrorKind::InvalidData,
                format!("{path}: bad ring magic"),
            ));
        }
        ring.mask = ring.u32_at(Shmhdr::Off_offset_mask).load(Ordering::SeqCst) as u64;
        ring.maxmsg = ring.u32_at(Shmhdr::Off_max_msg_size).load(Ordering::SeqCst) as usize;
        ring.datastart = ring.u32_at(Shmhdr::Off_datastart).load(Ordering::SeqCst) as usize;
        if ring.datastart + ring.mask as usize + 1 + ring.maxmsg > len {
            return Err(io::Error::new(
                io::ErrorKind::InvalidData,
                format!("{path}: ring geometry exceeds the file"),
            ));
        }
        // a message is at least its type and length, which every read and
        // park looks at, so a smaller maximum is a ring no accessor can read
        if ring.maxmsg < 8 {
            return Err(io::Error::new(
                io::ErrorKind::InvalidData,
                format!(
                    "{path}: maximum message of {} bytes holds no header",
                    ring.maxmsg
                ),
            ));
        }
        Ok(ring)
    }

    /// Returns the byte at byte OFF of the mapping.
    fn u8_at(&self, off: usize) -> &AtomicU8 {
        let p = self.map.at(off, 1);
        // SAFETY: p lies in the mapping, which lives as long as &self, and a
        // byte has no alignment to keep
        unsafe { AtomicU8::from_ptr(p) }
    }

    /// Returns the u32 at byte OFF of the mapping, which must be aligned.
    fn u32_at(&self, off: usize) -> &AtomicU32 {
        let p = self.map.at(off, 4);
        assert!(p.addr().is_multiple_of(4), "unaligned u32 at {off}");
        // SAFETY: p lies in the mapping, which lives as long as &self, and is
        // aligned, checked above
        unsafe { AtomicU32::from_ptr(p.cast()) }
    }

    /// Returns the u64 at byte OFF of the mapping, which must be aligned.
    fn u64_at(&self, off: usize) -> &AtomicU64 {
        let p = self.map.at(off, 8);
        assert!(p.addr().is_multiple_of(8), "unaligned u64 at {off}");
        // SAFETY: p lies in the mapping, which lives as long as &self, and is
        // aligned, checked above
        unsafe { AtomicU64::from_ptr(p.cast()) }
    }

    /// Copies the bytes from byte OFF of the mapping into DST.
    fn copy_out(&self, off: usize, dst: &mut [u8]) {
        let p = self.map.at(off, dst.len());
        // SAFETY: the source lies in the mapping, checked by at, and DST is
        // memory of this process, so the two cannot overlap
        unsafe { std::ptr::copy_nonoverlapping(p, dst.as_mut_ptr(), dst.len()) };
    }

    /// Copies SRC into the mapping from byte OFF.
    fn copy_in(&self, off: usize, src: &[u8]) {
        let p = self.map.at(off, src.len());
        // SAFETY: the destination lies in the mapping, checked by at, and SRC
        // is memory of this process, so the two cannot overlap
        unsafe { std::ptr::copy_nonoverlapping(src.as_ptr(), p, src.len()) };
    }

    /// Returns the mapping's byte offset of byte FROM of the message at ring
    /// offset OFF, where N more bytes of the message follow.  A message never
    /// wraps, and is never longer than the ring's maximum message.
    fn msg_at(&self, off: u64, from: usize, n: usize) -> usize {
        assert!(
            from.checked_add(n).is_some_and(|end| end <= self.maxmsg),
            "message bytes {from}..+{n} exceed the ring's {} byte maximum",
            self.maxmsg
        );
        self.datastart + (off & self.mask) as usize + from
    }

    /// Returns the length that the message at ring offset OFF declares.
    fn msg_len(&self, off: u64) -> usize {
        let mut len = [0u8; 4];
        self.copy_out(self.msg_at(off, 4, 4), &mut len);
        u32::from_le_bytes(len) as usize
    }

    /// Copies bytes of the message at ring offset OFF, from byte FROM, into DST.
    fn read_msg(&self, off: u64, from: usize, dst: &mut [u8]) {
        self.copy_out(self.msg_at(off, from, dst.len()), dst);
    }

    /// Copies the message SRC into the ring at ring offset OFF.
    fn write_msg(&self, off: u64, src: &[u8]) {
        self.copy_in(self.msg_at(off, 0, src.len()), src);
    }

    /// Returns the byte offset of reader slot I.
    fn member(i: usize) -> usize {
        Shmhdr::Sizeof + Shmember::Sizeof * i
    }

    /// Returns the number of reader slots in use, never more than the control
    /// area holds.
    fn nmember(&self) -> usize {
        let n = self.u32_at(Shmhdr::Off_n_shmember).load(Ordering::SeqCst);
        let max = self.u32_at(Shmhdr::Off_max_shmember).load(Ordering::SeqCst);
        n.min(max) as usize
    }

    /// Returns true when the ring's writer runs in signaled mode, so that its
    /// endpoints park and their peers wake them.  The creator sets the flag once.
    fn signaled(&self) -> bool {
        self.u8_at(Shmhdr::Off_signaled).load(Ordering::SeqCst) != 0
    }

    /// Returns true when the ring's writer marked it finished.
    fn eof(&self) -> bool {
        self.u8_at(Shmhdr::Off_eof).load(Ordering::SeqCst) != 0
    }

    /// Returns the write offset below which the writer has room for one more
    /// message: the slowest reader's offset plus the body, less two maximum
    /// messages.
    fn write_limit(&self) -> u64 {
        let slowest = (0..self.nmember())
            .map(|i| {
                self.u64_at(Ring::member(i) + Shmember::Off_offset)
                    .load(Ordering::SeqCst)
            })
            .min()
            .unwrap_or(0);
        slowest + self.mask + 1 - 2 * self.maxmsg as u64
    }
}

/// Returns OFF advanced past a message of N bytes, to the next multiple of 64.
fn add_offset(off: u64, n: usize) -> u64 {
    (off + n as u64 + 63) & !63
}

/// The read side: the ring and this process's slot on it.
struct Reader {
    ring: Ring,
    slot: usize,
    /// The bytes of the message at the slot offset already copied out.
    part: usize,
    /// The FIFO that wakes the ring's writer, and its descriptor, opened at the
    /// first wakeup.
    wake_path: String,
    wake: Option<File>,
    /// The FIFO this reader parks on, when the ring is signaled.
    park_path: String,
}

/// The write side's wakeups: the path of a reader slot's FIFO is WAKE_PREFIX
/// followed by the slot number, and WAKE holds each slot's descriptor, opened at
/// the first wakeup of that slot.
struct Waker {
    wake_prefix: String,
    wake: Vec<Option<File>>,
}

/// A native-api userproc's pair of rings to its gateway.
pub struct ShmPair {
    rx: Mutex<Reader>,
    tx: Mutex<Ring>,
    /// Locked after TX, by the write that wakes the out ring's readers.
    tx_wake: Mutex<Waker>,
    /// The FIFO the writer of the out ring parks on, when that ring is signaled.
    tx_park_path: String,
    /// The FIFOs this process parks on as the in ring's reader and as the out
    /// ring's writer, each opened at the first park that can open it.  They
    /// live outside the locks so that a close can wake a read or a write parked
    /// on one.
    rx_park: OnceLock<File>,
    tx_park: OnceLock<File>,
    closed: AtomicBool,
}

/// What a `-proc:` argument names.
pub struct ProcSpec {
    /// The process id x2sup assigned.
    pub proc_id: ProcId,
    /// The ring the gateway writes and this process reads.
    pub in_path: String,
    /// The ring this process writes and the gateway reads.
    pub out_path: String,
    /// The FIFO that wakes the in ring's writer.
    pub in_wake: String,
    /// The path that a reader slot's number completes into the FIFO waking that
    /// reader of the out ring.
    pub out_wake: String,
    /// The path that this process's reader slot number completes into the FIFO
    /// it parks on as the in ring's reader.
    pub in_park: String,
    /// The FIFO this process parks on as the out ring's writer.
    pub out_park: String,
    /// The name this process's metrics are stored under: the userproc name the
    /// spec gives as `nick`, or the proc id as the spec spells it.
    pub owner: String,
    /// The process's metrics ring, `<prefix>-<id>.prmon-0.ams`, which x2sup
    /// makes before the fork with x2mon as its reader.  None when the spec
    /// names no prefix: lib_ams then keeps its segments in private memory, and
    /// there is no ring to find.
    pub prmon_path: Option<String>,
    /// The path that a reader slot's number completes into the FIFO waking that
    /// reader of the metrics ring.
    pub prmon_wake: String,
}

/// Returns the proc id TEXT names, `[<cluster>.]<proctype>-<node>-<index>`, when
/// its process type is PROCTYPE.  The codecs print a process type and read
/// none, so the caller names the one it expects: a userproc's `-proc:` names a
/// user, and an x2bench worker's name an x2bench.
pub fn parse_proc_id(text: &str, proctype: Proctype) -> Option<ProcId> {
    let text = text.rsplit('.').next()?;
    let mut part = text.rsplitn(3, '-');
    let index: u16 = part.next()?.parse().ok()?;
    let node: u16 = part.next()?.parse().ok()?;
    let mut ret = None;
    if part.next()? == proctype.print() {
        let mut id = ProcId::default();
        id.set_proctype(proctype.value);
        id.set_nodeidx(node);
        id.set_procidx(index);
        ret = Some(id);
    }
    ret
}

/// Returns the segment directory: /dev/shm on Linux, and the RAM disk
/// /Volumes/shm on macOS.
fn shm_dir() -> &'static str {
    if cfg!(target_os = "macos") {
        "/Volumes/shm"
    } else {
        "/dev/shm"
    }
}

/// Returns NAME's path in the segment directory, or NAME itself when it is
/// already a path.
fn shm_path(name: String) -> String {
    if name.starts_with('/') {
        name
    } else {
        let dir = shm_dir();
        format!("{dir}/{name}")
    }
}

/// Returns the ring file lib_ams names for group GRP under PREFIX:
/// `<prefix>-<grp>.ams` in the segment directory.
fn ring_path(prefix: &str, grp: &str) -> String {
    shm_path(format!("{prefix}-{grp}.ams"))
}

/// Returns the FIFO that wakes the endpoint ROLE of the ring of group GRP under
/// PREFIX: ROLE `w` is the ring's writer, and a slot number is that reader.
fn wake_path(prefix: &str, grp: &str, role: &str) -> String {
    shm_path(format!("{prefix}.wake/{grp}.{role}"))
}

/// Returns the spec SPEC holds, the text after `-proc:`.  SPEC is a
/// comma-separated list of key:value tokens -- id, prefix, in, out, nick, gw and
/// shadow -- and a token without a colon is the id, as lib_ams reads it.  This
/// client attaches over the shm pair alone, so the spec must name the id and
/// both rings; nick names the metrics' owner, and gw is accepted and unused.
/// The metrics ring's group is the id's, `<id>.prmon-0`, as lib_ams prints a
/// group id, so it is spelled from the id's own text without the cluster prefix
/// the text may lead with, which lib_ams prints none of.  Refused when a key is
/// unknown, the id is named twice, one ring is named without the other, no ring
/// is named, or shadow is set, since this client keeps no checkpoint to shadow.
pub fn parse_proc_spec(spec: &str) -> Result<ProcSpec, String> {
    let mut id = None;
    let mut prefix = "";
    let mut in_grp = None;
    let mut out_grp = None;
    let mut nick = "";
    for token in spec.split(',').filter(|t| !t.is_empty()) {
        let (key, value) = token.split_once(':').unwrap_or(("id", token));
        match key {
            "id" if id.is_none() => id = Some(value),
            "id" => return Err(format!("-proc:{spec}: id named twice")),
            "prefix" => prefix = value,
            "in" => in_grp = Some(value),
            "out" => out_grp = Some(value),
            "nick" => nick = value,
            "gw" => {}
            "shadow" if matches!(value, "N" | "false" | "0") => {}
            "shadow" => return Err(format!("-proc:{spec}: shadow is not supported")),
            _ => return Err(format!("-proc:{spec}: unknown key {key:?}")),
        }
    }
    let id = id.ok_or_else(|| format!("-proc:{spec}: no proc id"))?;
    let proc_id = parse_proc_id(id, Proctype::user)
        .ok_or_else(|| format!("-proc:{spec}: bad proc id {id:?}"))?;
    // C++ prints a process id without the cluster the id text may lead with, so the
    // metrics ring and the owner are named from the bare id
    let id = id.rsplit('.').next().unwrap_or(id);
    match (in_grp, out_grp) {
        (Some(in_grp), Some(out_grp)) => Ok(ProcSpec {
            proc_id,
            in_path: ring_path(prefix, in_grp),
            out_path: ring_path(prefix, out_grp),
            in_wake: wake_path(prefix, in_grp, "w"),
            out_wake: wake_path(prefix, out_grp, ""),
            in_park: wake_path(prefix, in_grp, ""),
            out_park: wake_path(prefix, out_grp, "w"),
            owner: if nick.is_empty() { id } else { nick }.to_string(),
            prmon_path: (!prefix.is_empty()).then(|| ring_path(prefix, &format!("{id}.prmon-0"))),
            prmon_wake: wake_path(prefix, &format!("{id}.prmon-0"), ""),
        }),
        _ => Err(format!("-proc:{spec}: expected both rings, in and out")),
    }
}

/// Returns this process's arguments with the `-proc:` one taken out.  x2sup
/// appends it to the command line of a native-api userproc, and a tool parses
/// this rather than the raw command line, so it runs the same whether x2sup
/// launched it or a person did.  The program name is left out.
pub fn args() -> Vec<String> {
    std::env::args()
        .skip(1)
        .filter(|arg| !arg.starts_with("-proc:"))
        .collect()
}

/// Returns the text after `-proc:` in this process's command line, the argument
/// x2sup appends when it launches a userproc.
pub fn proc_arg() -> Option<String> {
    std::env::args().find_map(|a| a.strip_prefix("-proc:").map(str::to_string))
}

/// Returns this process's pid as the host sees it.  In a pid namespace of its
/// own, as a userproc runs, /proc stays the host's procfs, which resolves
/// /proc/self to that pid, and every pid a ring records is the host's.
fn host_pid() -> i32 {
    std::fs::read_link("/proc/self")
        .ok()
        .and_then(|p| p.to_str().and_then(|s| s.parse::<i32>().ok()))
        .filter(|&pid| pid > 0)
        .unwrap_or_else(sys::pid)
}

impl ShmPair {
    /// Opens the rings SPEC names: takes this process's reader slot on the in
    /// ring and the writer lock on the out ring.
    pub fn open(spec: &ProcSpec) -> io::Result<ShmPair> {
        let pid = host_pid();
        let rx = Ring::open(&spec.in_path)?;
        let slot = (0..rx.nmember())
            .find(|&i| {
                // the member id is a packed message, read through its codec
                let mut bytes = [0u8; GrpmemberId::SIZE];
                rx.copy_out(Ring::member(i) + Shmember::Off_grpmember_id, &mut bytes);
                let id = GrpmemberId::decode_fixed(&bytes);
                id.proc_id == spec.proc_id && id.flags.r()
            })
            .ok_or_else(|| {
                io::Error::new(
                    io::ErrorKind::NotFound,
                    format!("{}: no reader slot for this process", spec.in_path),
                )
            })?;
        rx.u32_at(Ring::member(slot) + Shmember::Off_pid)
            .store(pid as u32, Ordering::SeqCst);
        let tx = Ring::open(&spec.out_path)?;
        sys::lock_exclusive(&tx.file)?;
        tx.u32_at(Shmhdr::Off_writer_pid)
            .store(pid as u32, Ordering::SeqCst);
        Ok(ShmPair {
            rx: Mutex::new(Reader {
                ring: rx,
                slot,
                part: 0,
                wake_path: spec.in_wake.clone(),
                wake: None,
                park_path: format!("{}{slot}", spec.in_park),
            }),
            tx: Mutex::new(tx),
            tx_wake: Mutex::new(Waker {
                wake_prefix: spec.out_wake.clone(),
                wake: Vec::new(),
            }),
            tx_park_path: spec.out_park.clone(),
            rx_park: OnceLock::new(),
            tx_park: OnceLock::new(),
            closed: AtomicBool::new(false),
        })
    }

    /// Marks the pair closed: a read in progress returns end of file, and a
    /// write waiting for room fails.  Either one parked on its FIFO is woken.
    pub fn close(&self) {
        self.closed.store(true, Ordering::SeqCst);
        for park in [&self.rx_park, &self.tx_park] {
            if let Some(f) = park.get() {
                let _ = (&*f).write(&[1]);
            }
        }
    }

    /// Copies whole messages, and the head of one that does not fit, from the in
    /// ring into BUF, and returns the bytes copied.  Waits for a message for
    /// POLL, and then fails with WouldBlock.  Returns zero at end of file: the
    /// pair was closed, or the gateway marked the ring finished and drained.
    pub fn read(&self, buf: &mut [u8]) -> io::Result<usize> {
        self.read_until(buf, Instant::now() + POLL)
    }

    /// Reads as `read` does, waiting for a message until DEADLINE.
    fn read_until(&self, buf: &mut [u8], deadline: Instant) -> io::Result<usize> {
        let mut rd = self.rx.lock().unwrap_or_else(|e| e.into_inner());
        loop {
            let copied = drain_ring(&mut rd, buf);
            if copied > 0 {
                return Ok(copied);
            }
            if self.closed.load(Ordering::SeqCst) {
                return Ok(0);
            }
            if rd.ring.eof() {
                // The drain loaded woff before this eof load, so a last message can land
                // between them: drain once more, and zero bytes are then the end of file.
                return Ok(drain_ring(&mut rd, buf));
            }
            let now = Instant::now();
            if now >= deadline {
                return Err(io::Error::from(io::ErrorKind::WouldBlock));
            }
            let park = rd.ring.signaled() && park_reader(&rd, &self.rx_park, deadline - now);
            if !park {
                std::hint::spin_loop();
            }
        }
    }

    /// Writes each frame of BUF, which holds whole frames, as one message on the
    /// out ring, waiting for room as long as the gateway lags, then wakes the
    /// readers that parked on the ring.  A close of the pair ends the wait.
    pub fn write(&self, buf: &[u8]) -> io::Result<()> {
        let tx = self.tx.lock().unwrap_or_else(|e| e.into_inner());
        let mut waker = self.tx_wake.lock().unwrap_or_else(|e| e.into_inner());
        let mut pos = 0;
        while pos + 8 <= buf.len() {
            let len = u32::from_le_bytes([buf[pos + 4], buf[pos + 5], buf[pos + 6], buf[pos + 7]])
                as usize;
            if len < 8 || pos + len > buf.len() {
                return Err(io::Error::new(io::ErrorKind::InvalidInput, "partial frame"));
            }
            if len > tx.maxmsg {
                return Err(io::Error::new(
                    io::ErrorKind::InvalidInput,
                    format!("frame of {len} bytes exceeds the ring"),
                ));
            }
            loop {
                if self.closed.load(Ordering::SeqCst) {
                    return Err(io::Error::from(io::ErrorKind::BrokenPipe));
                }
                if try_put(&tx, &buf[pos..pos + len]) {
                    break;
                }
                // the reader that frees the room may be parked on what this
                // write already published, so its wakeup goes before the wait
                wake_readers(&tx, &mut waker);
                let park =
                    tx.signaled() && park_writer(&tx, &self.tx_park, &self.tx_park_path, POLL);
                if !park {
                    std::hint::spin_loop();
                }
            }
            pos += len;
        }
        wake_readers(&tx, &mut waker);
        Ok(())
    }
}

/// Writes the message MSG at the ring's write offset and publishes it, and
/// returns true; returns false, writing nothing, when the slowest reader leaves
/// no room for it.
fn try_put(tx: &Ring, msg: &[u8]) -> bool {
    let woff = tx.u64_at(Shmhdr::Off_woff).load(Ordering::SeqCst);
    let room = woff < tx.write_limit();
    if room {
        tx.write_msg(woff, msg);
        tx.u64_at(Shmhdr::Off_woff)
            .store(add_offset(woff, msg.len()), Ordering::SeqCst);
    }
    room
}

/// A ring this process writes and never waits on: a message the ring has no
/// room for is refused, and the caller offers it again later.  This is how a
/// process writes its metrics ring.  lib_ams's publish step never holds its
/// loop for the monitor, since a monitor that stopped reading would otherwise
/// stop every producer on the node, and a caller of this writer keeps the same
/// rule.  The writer lock is taken at open, as lib_ams takes it, so a second
/// writer of the ring is refused.
pub struct RingWriter {
    ring: Ring,
    waker: Waker,
}

impl RingWriter {
    /// Opens the ring file at PATH for writing: takes its writer lock and
    /// records this process as its writer.  WAKE_PREFIX is the path that a
    /// reader slot's number completes into the FIFO waking that reader.
    pub fn open(path: &str, wake_prefix: &str) -> io::Result<RingWriter> {
        let ring = Ring::open(path)?;
        sys::lock_exclusive(&ring.file)?;
        ring.u32_at(Shmhdr::Off_writer_pid)
            .store(host_pid() as u32, Ordering::SeqCst);
        Ok(RingWriter {
            ring,
            waker: Waker {
                wake_prefix: wake_prefix.to_string(),
                wake: Vec::new(),
            },
        })
    }

    /// Returns the longest message the ring carries.
    pub fn max_msg(&self) -> usize {
        self.ring.maxmsg
    }

    /// Writes MSG, one whole frame no longer than [`RingWriter::max_msg`], as one
    /// message, and returns true; returns false, writing nothing, when the
    /// ring has no room for it or MSG is no frame the ring can carry.
    pub fn try_write(&mut self, msg: &[u8]) -> bool {
        msg.len() >= 8 && msg.len() <= self.ring.maxmsg && try_put(&self.ring, msg)
    }

    /// Wakes every reader that parked on the ring waiting for a message.  A
    /// caller wakes once after a batch of writes, not after each.
    pub fn wake(&mut self) {
        wake_readers(&self.ring, &mut self.waker);
    }
}

/// Copies what RD's ring holds for its slot into BUF and returns the bytes copied.
/// A message is consumed once all of it has been copied, so one longer than BUF
/// comes out over several calls.  Wakes the ring's writer when it parked for room
/// and half the ring is free again.
fn drain_ring(rd: &mut Reader, buf: &mut [u8]) -> usize {
    let ring = &rd.ring;
    let slot_off = ring.u64_at(Ring::member(rd.slot) + Shmember::Off_offset);
    let mut copied = 0;
    loop {
        let woff = ring.u64_at(Shmhdr::Off_woff).load(Ordering::SeqCst);
        let roff = slot_off.load(Ordering::SeqCst);
        if roff + 8 > woff || copied == buf.len() {
            break;
        }
        let len = ring.msg_len(roff);
        if len < 8 || len > ring.maxmsg || roff + len as u64 > woff {
            break;
        }
        let n = (len - rd.part).min(buf.len() - copied);
        ring.read_msg(roff, rd.part, &mut buf[copied..copied + n]);
        copied += n;
        rd.part += n;
        if rd.part < len {
            break;
        }
        rd.part = 0;
        slot_off.store(add_offset(roff, len), Ordering::SeqCst);
    }
    if copied > 0 {
        let sleeping = ring.u32_at(Shmhdr::Off_writer_sleeping);
        let lag =
            ring.u64_at(Shmhdr::Off_woff).load(Ordering::SeqCst) - slot_off.load(Ordering::SeqCst);
        if sleeping.load(Ordering::SeqCst) != 0 && lag <= ring.mask.div_ceil(2) {
            sleeping.store(0, Ordering::SeqCst);
            let pid = ring.u32_at(Shmhdr::Off_writer_pid).load(Ordering::SeqCst) as i32;
            // a wakeup that reached no FIFO leaves the writer parked, so its flag
            // goes back up and the next read that drains the ring tries again
            if pid > 0 && !wake(&mut rd.wake, &rd.wake_path) {
                sleeping.store(1, Ordering::SeqCst);
            }
        }
    }
    copied
}

/// Returns true when RING holds a whole message for the reader at offset ROFF.
fn has_msg(ring: &Ring, roff: u64) -> bool {
    let woff = ring.u64_at(Shmhdr::Off_woff).load(Ordering::SeqCst);
    roff + 8 <= woff && {
        let len = ring.msg_len(roff);
        len >= 8 && len <= ring.maxmsg && roff + len as u64 <= woff
    }
}

/// Parks RD on its slot's FIFO until the ring's writer wakes it, the pair closes,
/// or TIMEOUT passes, and returns true; returns false without waiting when a
/// message raced in, or when the FIFO cannot be had or waited on, in which
/// case the caller polls.  The slot's sleeping flag goes up, and the ring is re-checked after a
/// full fence: the writer may have read the flag down just before it went up,
/// and skipped the wakeup.  The flag comes down however the wait ends, so a
/// reader that is not waiting never asks for a wakeup.
fn park_reader(rd: &Reader, park: &OnceLock<File>, timeout: Duration) -> bool {
    let Some(fifo) = park_fifo(park, &rd.park_path) else {
        return false;
    };
    let ring = &rd.ring;
    let sleeping = ring.u32_at(Ring::member(rd.slot) + Shmember::Off_sleeping);
    let roff = ring
        .u64_at(Ring::member(rd.slot) + Shmember::Off_offset)
        .load(Ordering::SeqCst);
    sleeping.store(1, Ordering::SeqCst);
    fence(Ordering::SeqCst);
    let parked = !has_msg(ring, roff) && wait_fifo(fifo, timeout);
    sleeping.store(0, Ordering::SeqCst);
    parked
}

/// Parks the writer of TX on the ring's writer FIFO at PATH until a reader frees
/// room and wakes it, the pair closes, or TIMEOUT passes, and returns true; returns
/// false without waiting when room appeared, or when the FIFO cannot be had or
/// waited on, in which case the caller retries.  The handshake is the reader's mirrored: the
/// flag goes up, the room is re-checked after a full fence.  The reader that
/// wakes the writer takes the flag down before it sends; a wait that ends any
/// other way takes it down here.
fn park_writer(tx: &Ring, park: &OnceLock<File>, path: &str, timeout: Duration) -> bool {
    let Some(fifo) = park_fifo(park, path) else {
        return false;
    };
    let sleeping = tx.u32_at(Shmhdr::Off_writer_sleeping);
    sleeping.store(1, Ordering::SeqCst);
    fence(Ordering::SeqCst);
    let woff = tx.u64_at(Shmhdr::Off_woff).load(Ordering::SeqCst);
    let parked = woff >= tx.write_limit() && wait_fifo(fifo, timeout);
    sleeping.store(0, Ordering::SeqCst);
    parked
}

/// Returns the FIFO at PATH that PARK holds, opening it into PARK when no
/// earlier park could.  A failed open leaves PARK empty, so the next park tries
/// again, as lib_ams's OpenWakeFifo does: the wake directory may be gone for a
/// moment while its ring is remade.  The endpoint's lock admits one opener at a
/// time.
fn park_fifo<'a>(park: &'a OnceLock<File>, path: &str) -> Option<&'a File> {
    if park.get().is_none()
        && let Some(f) = open_park_fifo(path)
    {
        let _ = park.set(f);
    }
    park.get()
}

/// Waits up to TIMEOUT for a byte on FIFO, then reads every byte waiting, and
/// returns false when the wait failed and waited for nothing.  Wakeups that
/// arrive before the drain read as one: each says only that the peer moved,
/// and one look at the ring answers all of them.
fn wait_fifo(mut fifo: &File, timeout: Duration) -> bool {
    let ok = sys::poll_readable(&fifo, timeout).is_ok();
    let mut buf = [0u8; 64];
    while matches!(fifo.read(&mut buf), Ok(n) if n > 0) {}
    ok
}

/// Returns true when META describes a wake directory this process may use: a
/// directory this account owns with mode 0700.  The segment directory is open
/// to every account, so a directory another account made first could hold a
/// FIFO planted under the name this process is about to wait on.
fn own_wake_dir(meta: &std::fs::Metadata) -> bool {
    meta.is_dir() && meta.uid() == sys::euid() && meta.mode() & 0o777 == 0o700
}

/// Opens the FIFO at PATH, which a peer writes to wake this endpoint, making the
/// wake directory and the FIFO when they are missing, as lib_ams does at an
/// endpoint's first park.  The FIFO is opened for reading and writing, so it
/// never reads as end of file when a waker closes it.  Returns None when the
/// directory is not one this process may use, or the file is no FIFO.
fn open_park_fifo(path: &str) -> Option<File> {
    let dir = Path::new(path).parent()?;
    let made = DirBuilder::new().mode(0o700).create(dir).is_ok();
    if !made && !std::fs::symlink_metadata(dir).is_ok_and(|m| own_wake_dir(&m)) {
        return None;
    }
    match sys::mkfifo(path, 0o600) {
        Ok(()) => {}
        // the FIFO an earlier owner of the endpoint made
        Err(e) if e.kind() == io::ErrorKind::AlreadyExists => {}
        Err(_) => return None,
    }
    OpenOptions::new()
        .read(true)
        .write(true)
        .custom_flags(O_NONBLOCK_NOFOLLOW)
        .open(path)
        .ok()
        .filter(|f| f.metadata().is_ok_and(|m| m.file_type().is_fifo()))
}

/// Wakes every reader of RING that parked waiting for a message, through the
/// FIFO descriptors WAKER holds.
fn wake_readers(ring: &Ring, waker: &mut Waker) {
    for i in 0..ring.nmember() {
        let m = Ring::member(i);
        let pid = ring.u32_at(m + Shmember::Off_pid).load(Ordering::SeqCst) as i32;
        if pid > 0
            && ring
                .u32_at(m + Shmember::Off_sleeping)
                .load(Ordering::SeqCst)
                != 0
        {
            if waker.wake.len() <= i {
                waker.wake.resize_with(i + 1, || None);
            }
            let path = format!("{}{i}", waker.wake_prefix);
            wake(&mut waker.wake[i], &path);
        }
    }
}

/// Writes one byte to the FIFO at PATH, which wakes the lib_ams process parked at
/// that ring endpoint.  FD holds the descriptor, which the first wakeup opens and
/// every later one reuses.  The FIFO is opened for reading and writing and never
/// read: with a read end of its own the descriptor stays good while the endpoint
/// passes from one process to the next, and a write never raises SIGPIPE.  A
/// FIFO that is missing, or a file that is no FIFO, takes no wakeup, and a full
/// FIFO already holds one.  Returns true when FD holds the FIFO, so that the byte
/// went in or the FIFO already held one.
fn wake(fd: &mut Option<File>, path: &str) -> bool {
    if fd.is_none() {
        *fd = OpenOptions::new()
            .read(true)
            .write(true)
            .custom_flags(O_NONBLOCK_NOFOLLOW)
            .open(path)
            .ok()
            .filter(|f| f.metadata().is_ok_and(|m| m.file_type().is_fifo()));
    }
    if let Some(f) = fd {
        let _ = f.write(&[1]);
    }
    fd.is_some()
}

/// Makes the file of a signaled ring at PATH whose body is MASK + 1 bytes and
/// whose messages are at most MAXMSG, with one reader slot, held by this
/// process, as a creator would make it for a test.
#[cfg(test)]
pub(crate) fn make_test_ring(path: &str, mask: u32, maxmsg: u32) {
    let datastart = 4096u32;
    let len = (datastart + mask + 1 + maxmsg) as usize;
    let mut bytes = vec![0u8; len];
    let mut put = |off: usize, v: u32| bytes[off..off + 4].copy_from_slice(&v.to_le_bytes());
    put(Shmhdr::Off_magic, Shmhdr::default().magic);
    put(Shmhdr::Off_max_msg_size, maxmsg);
    put(Shmhdr::Off_offset_mask, mask);
    put(Shmhdr::Off_n_shmember, 1);
    put(Shmhdr::Off_max_shmember, 2);
    put(Shmhdr::Off_datastart, datastart);
    put(Shmhdr::Off_writer_pid, std::process::id());
    put(Ring::member(0) + Shmember::Off_pid, std::process::id());
    bytes[Shmhdr::Off_signaled] = 1;
    std::fs::write(path, bytes).unwrap();
}

#[cfg(test)]
mod tests {
    use super::*;

    // The key form x2sup appends parses to the id and the two ring files, and a
    // value lib_ams would refuse is refused here too.
    #[test]
    fn proc_spec_reads_the_key_form() {
        let spec = parse_proc_spec("id:dev1.user-0-2,prefix:x2-7,in:a,out:b,nick:rd").unwrap();
        assert_eq!(spec.proc_id.nodeidx(), 0);
        assert_eq!(spec.proc_id.procidx(), 2);
        let dir = if cfg!(target_os = "macos") {
            "/Volumes/shm"
        } else {
            "/dev/shm"
        };
        assert_eq!(spec.in_path, format!("{dir}/x2-7-a.ams"));
        assert_eq!(spec.out_path, format!("{dir}/x2-7-b.ams"));
        assert_eq!(spec.in_wake, format!("{dir}/x2-7.wake/a.w"));
        assert_eq!(spec.out_wake, format!("{dir}/x2-7.wake/b."));
        assert_eq!(spec.in_park, format!("{dir}/x2-7.wake/a."));
        assert_eq!(spec.out_park, format!("{dir}/x2-7.wake/b.w"));
        assert_eq!(spec.owner, "rd");
        assert_eq!(
            spec.prmon_path,
            Some(format!("{dir}/x2-7-user-0-2.prmon-0.ams"))
        );
        assert_eq!(
            spec.prmon_wake,
            format!("{dir}/x2-7.wake/user-0-2.prmon-0.")
        );
        assert!(parse_proc_spec("user-0-2,prefix:x2-7,in:a,out:b").is_ok());
        for bad in [
            "user-0-2,user-0-3,in:a,out:b",
            "id:user-0-2,in:a",
            "id:user-0-2,gw:127.0.0.1:1",
            "id:user-0-2,in:a,out:b,shadow:Y",
            "id:user-0-2,in:a,out:b,color:red",
            "id:x2gw-0-0,in:a,out:b",
        ] {
            assert!(parse_proc_spec(bad).is_err(), "{bad}");
        }
    }

    /// A directory of its own for one test's ring files and wake FIFOs.
    fn test_dir(name: &str) -> String {
        let dir = std::env::temp_dir().join(format!("x2-shm-{}-{name}", std::process::id()));
        let _ = std::fs::remove_dir_all(&dir);
        std::fs::create_dir_all(&dir).unwrap();
        dir.to_str().unwrap().to_string()
    }

    /// Makes the file of a signaled ring at PATH with one reader slot, held by
    /// this process, and returns it mapped.
    fn make_ring(path: &str) -> Ring {
        make_test_ring(path, 65535, 1024);
        Ring::open(path).unwrap()
    }

    /// Publishes one message of N bytes on RING, as its writer.
    fn publish(ring: &Ring, n: usize) {
        let woff = ring.u64_at(Shmhdr::Off_woff).load(Ordering::SeqCst);
        let mut header = [0u8; 8];
        header[4..].copy_from_slice(&(n as u32).to_le_bytes());
        ring.write_msg(woff, &header);
        ring.u64_at(Shmhdr::Off_woff)
            .store(add_offset(woff, n), Ordering::SeqCst);
    }

    /// Waits for FLAG to read 1, as a peer does before it decides to wake.
    fn until_raised(flag: &AtomicU32) {
        let start = Instant::now();
        while flag.load(Ordering::SeqCst) == 0 {
            assert!(start.elapsed() < Duration::from_secs(5), "never parked");
            std::thread::yield_now();
        }
    }

    fn reader(dir: &str) -> Reader {
        Reader {
            ring: make_ring(&format!("{dir}/in.ams")),
            slot: 0,
            part: 0,
            wake_path: format!("{dir}/x.wake/in.w"),
            wake: None,
            park_path: format!("{dir}/x.wake/in.0"),
        }
    }

    /// A pair over a signaled in ring and out ring in DIR, with its FIFOs in
    /// x.wake there.
    fn pair(dir: &str) -> ShmPair {
        ShmPair {
            rx: Mutex::new(reader(dir)),
            tx: Mutex::new(make_ring(&format!("{dir}/out.ams"))),
            tx_wake: Mutex::new(Waker {
                wake_prefix: format!("{dir}/x.wake/out."),
                wake: Vec::new(),
            }),
            tx_park_path: format!("{dir}/x.wake/out.w"),
            rx_park: OnceLock::new(),
            tx_park: OnceLock::new(),
            closed: AtomicBool::new(false),
        }
    }

    // A reader with nothing to read parks with its flag up, and a writer that
    // publishes, sees the flag and writes the slot's FIFO wakes it long before
    // its wait would end.  The flag is down once it returns.  Each side maps
    // the ring on its own, as the two processes would.  The writer may publish
    // before the reader's re-check, which then finds the message and does not
    // park, so the test holds the return to time alone.
    #[test]
    fn a_parked_reader_wakes_on_the_writers_byte() {
        let dir = test_dir("rdwake");
        let rd = reader(&dir);
        let park_path = rd.park_path.clone();
        let parked = std::thread::spawn(move || {
            let start = Instant::now();
            (
                park_reader(&rd, &OnceLock::new(), Duration::from_secs(10)),
                start.elapsed(),
            )
        });
        let ring = Ring::open(&format!("{dir}/in.ams")).unwrap();
        let sleeping = ring.u32_at(Ring::member(0) + Shmember::Off_sleeping);
        until_raised(sleeping);
        std::thread::sleep(Duration::from_millis(20));
        publish(&ring, 64);
        fence(Ordering::SeqCst);
        assert_eq!(sleeping.load(Ordering::SeqCst), 1);
        assert!(wake(&mut None, &park_path));
        let (_, took) = parked.join().unwrap();
        assert!(took < Duration::from_secs(5), "{took:?}");
        assert_eq!(sleeping.load(Ordering::SeqCst), 0);
        let meta = std::fs::metadata(format!("{dir}/x.wake")).unwrap();
        assert_eq!(meta.mode() & 0o777, 0o700);
        std::fs::remove_dir_all(dir).unwrap();
    }

    // A message already on the ring keeps the reader from parking: it returns
    // at once, flag down, and never waits.
    #[test]
    fn a_reader_with_a_message_waiting_does_not_park() {
        let dir = test_dir("rdmsg");
        let rd = reader(&dir);
        publish(&rd.ring, 64);
        let start = Instant::now();
        assert!(!park_reader(&rd, &OnceLock::new(), Duration::from_secs(10)));
        assert!(start.elapsed() < Duration::from_secs(5));
        let sleeping = rd.ring.u32_at(Ring::member(0) + Shmember::Off_sleeping);
        assert_eq!(sleeping.load(Ordering::SeqCst), 0);
        std::fs::remove_dir_all(dir).unwrap();
    }

    // A writer with no room parks on the ring's writer FIFO, and a reader that
    // drains the ring, takes the flag down and writes the FIFO wakes it long
    // before its wait would end.
    #[test]
    fn a_parked_writer_wakes_when_a_reader_frees_room() {
        let dir = test_dir("wrwake");
        let tx = make_ring(&format!("{dir}/out.ams"));
        let path = format!("{dir}/x.wake/out.w");
        let full = tx.write_limit();
        tx.u64_at(Shmhdr::Off_woff).store(full, Ordering::SeqCst);
        let parked = {
            let path = path.clone();
            std::thread::spawn(move || {
                let start = Instant::now();
                park_writer(&tx, &OnceLock::new(), &path, Duration::from_secs(10));
                start.elapsed()
            })
        };
        let ring = Ring::open(&format!("{dir}/out.ams")).unwrap();
        let sleeping = ring.u32_at(Shmhdr::Off_writer_sleeping);
        until_raised(sleeping);
        std::thread::sleep(Duration::from_millis(20));
        ring.u64_at(Ring::member(0) + Shmember::Off_offset)
            .store(full, Ordering::SeqCst);
        sleeping.store(0, Ordering::SeqCst);
        assert!(wake(&mut None, &path));
        let took = parked.join().unwrap();
        assert!(took < Duration::from_secs(5), "{took:?}");
        assert!(ring.u64_at(Shmhdr::Off_woff).load(Ordering::SeqCst) < ring.write_limit());
        std::fs::remove_dir_all(dir).unwrap();
    }

    // A close wakes a read parked on its FIFO, which then returns end of file.
    #[test]
    fn a_close_ends_a_parked_read() {
        let dir = test_dir("close");
        let pair = pair(&dir);
        let ring = Ring::open(&format!("{dir}/in.ams")).unwrap();
        std::thread::scope(|s| {
            // one read with a deadline far past the bound below, so only the
            // close's byte can end its wait in time
            let read = s.spawn(|| {
                pair.read_until(&mut [0u8; 64], Instant::now() + Duration::from_secs(30))
            });
            until_raised(ring.u32_at(Ring::member(0) + Shmember::Off_sleeping));
            std::thread::sleep(Duration::from_millis(20));
            let closed = Instant::now();
            pair.close();
            assert_eq!(read.join().unwrap().unwrap(), 0);
            assert!(
                closed.elapsed() < Duration::from_secs(5),
                "{:?}",
                closed.elapsed()
            );
        });
        std::fs::remove_dir_all(dir).unwrap();
    }

    // Read an unsignaled ring while the gateway publishes one message at a
    // time, and check that the reads return at once and that the reader never
    // parks:
    // 1. Clear the in ring's signaled byte, and start a reader.
    // 2. For each of 21 messages, sleep 3ms with the ring empty, then publish
    //    it and spin until the reader has it.
    // 3. Repeat step 2 until the median read took under 50us, at most 5 times.
    // 4. Check that one try met the bound, and that the reader made no wake
    //    directory.
    // A read that fails, or that never returns, fails the test.  A reader that
    // slept between looks, by 20us doubling to 1ms, is inside a sleep of a
    // millisecond when each message lands, and its median is several hundred
    // microseconds on every try.  A busy host can spoil a try of a spinning
    // reader, and a later try then meets the bound.
    #[test]
    fn an_unsignaled_read_spins() {
        // the reader spins, and so does this thread while the read is due
        if std::thread::available_parallelism().map_or(1, |n| n.get()) < 2 {
            return;
        }
        const ROUNDS: usize = 21;
        const TRIES: usize = 5;
        const BOUND: Duration = Duration::from_micros(50);
        let dir = test_dir("spin");
        let pair = pair(&dir);
        let ring = Ring::open(&format!("{dir}/in.ams")).unwrap();
        ring.u8_at(Shmhdr::Off_signaled).store(0, Ordering::SeqCst);
        let base = Instant::now();
        let nread = AtomicU64::new(0);
        let read_at = AtomicU64::new(0);
        let best = std::thread::scope(|s| {
            s.spawn(|| {
                loop {
                    let deadline = Instant::now() + Duration::from_secs(10);
                    match pair.read_until(&mut [0u8; 256], deadline) {
                        Ok(0) => break,
                        Ok(n) => {
                            assert_eq!(n, 64);
                            read_at.store(base.elapsed().as_nanos() as u64, Ordering::SeqCst);
                            nread.fetch_add(1, Ordering::SeqCst);
                        }
                        Err(e) => panic!("the read failed: {e}"),
                    }
                }
            });
            let mut best = Duration::MAX;
            for _ in 0..TRIES {
                let mut took = Vec::new();
                for _ in 0..ROUNDS {
                    std::thread::sleep(Duration::from_millis(3));
                    let want = nread.load(Ordering::SeqCst) + 1;
                    let start = base.elapsed().as_nanos() as u64;
                    publish(&ring, 64);
                    let published = Instant::now();
                    while nread.load(Ordering::SeqCst) < want {
                        assert!(
                            published.elapsed() < Duration::from_secs(5),
                            "the read never returned"
                        );
                        std::hint::spin_loop();
                    }
                    took.push(Duration::from_nanos(read_at.load(Ordering::SeqCst) - start));
                }
                took.sort();
                best = best.min(took[ROUNDS / 2]);
                if best < BOUND {
                    break;
                }
            }
            pair.close();
            best
        });
        assert!(
            best < BOUND,
            "the median read took {best:?} on the best of {TRIES} tries"
        );
        assert!(
            !Path::new(&format!("{dir}/x.wake")).exists(),
            "the reader parked"
        );
        std::fs::remove_dir_all(dir).unwrap();
    }

    // A FIFO is made once: a second make at the path is AlreadyExists, and a
    // path holding a NUL never reaches the call.
    #[test]
    fn mkfifo_makes_once_and_refuses_a_nul() {
        let dir = test_dir("mkfifo");
        let path = format!("{dir}/f");
        sys::mkfifo(&path, 0o600).unwrap();
        let meta = std::fs::metadata(&path).unwrap();
        assert!(meta.file_type().is_fifo());
        assert_eq!(meta.mode() & 0o777, 0o600);
        let again = sys::mkfifo(&path, 0o600).unwrap_err();
        assert_eq!(again.kind(), io::ErrorKind::AlreadyExists);
        let nul = sys::mkfifo(&format!("{dir}/a\0b"), 0o600).unwrap_err();
        assert_eq!(nul.kind(), io::ErrorKind::InvalidInput);
        std::fs::remove_dir_all(dir).unwrap();
    }

    // poll on an empty FIFO waits out its timeout and answers false, and
    // answers true once a byte is in.  A wrong pollfd or nfds type would show
    // here as an error or a wait that never ends.
    #[test]
    fn poll_readable_waits_for_a_byte() {
        let dir = test_dir("poll");
        let path = format!("{dir}/x.wake/f");
        let fifo = open_park_fifo(&path).unwrap();
        let start = Instant::now();
        assert!(!sys::poll_readable(&fifo, Duration::from_millis(20)).unwrap());
        assert!(start.elapsed() >= Duration::from_millis(20));
        assert!(wake(&mut None, &path));
        assert!(sys::poll_readable(&fifo, Duration::from_secs(5)).unwrap());
        assert!(wait_fifo(&fifo, Duration::ZERO));
        assert!(!sys::poll_readable(&fifo, Duration::ZERO).unwrap());
        std::fs::remove_dir_all(dir).unwrap();
    }

    // A wake directory found in place with a mode other than 0700 is not
    // used, so no FIFO is opened in it.
    #[test]
    fn a_wake_dir_open_to_others_is_refused() {
        let dir = test_dir("wakedir");
        let wake_dir = format!("{dir}/x.wake");
        DirBuilder::new().mode(0o755).create(&wake_dir).unwrap();
        std::fs::set_permissions(
            &wake_dir,
            <std::fs::Permissions as std::os::unix::fs::PermissionsExt>::from_mode(0o755),
        )
        .unwrap();
        assert!(open_park_fifo(&format!("{wake_dir}/f")).is_none());
        std::fs::remove_dir_all(dir).unwrap();
    }

    // The writer lock is one holder's: a second open of the ring file is
    // refused while the first holds it.
    #[test]
    fn lock_exclusive_refuses_a_second_holder() {
        let dir = test_dir("flock");
        let path = format!("{dir}/out.ams");
        let ring = make_ring(&path);
        sys::lock_exclusive(&ring.file).unwrap();
        let other = Ring::open(&path).unwrap();
        assert!(sys::lock_exclusive(&other.file).is_err());
        drop(ring);
        sys::lock_exclusive(&other.file).unwrap();
        std::fs::remove_dir_all(dir).unwrap();
    }

    // A file that is no ring, or whose geometry runs past its end, is refused
    // before any accessor can reach past the mapping.
    #[test]
    fn open_refuses_a_bad_ring() {
        let dir = test_dir("badring");
        let short = format!("{dir}/short.ams");
        std::fs::write(&short, [0u8; 16]).unwrap();
        assert!(Ring::open(&short).is_err());
        let magic = format!("{dir}/magic.ams");
        std::fs::write(&magic, vec![0u8; 8192]).unwrap();
        assert!(Ring::open(&magic).is_err());
        let big = format!("{dir}/big.ams");
        make_ring(&big);
        let mut bytes = std::fs::read(&big).unwrap();
        bytes[Shmhdr::Off_offset_mask..Shmhdr::Off_offset_mask + 4]
            .copy_from_slice(&(1u32 << 20).to_le_bytes());
        std::fs::write(&big, bytes).unwrap();
        assert!(Ring::open(&big).is_err());
        std::fs::remove_dir_all(dir).unwrap();
    }

    // The accessors stop at the mapping's end, at a misaligned word, and at a
    // message range past the ring's maximum, rather than reach memory outside.
    #[test]
    fn the_accessors_stop_at_the_mapping() {
        let dir = test_dir("bounds");
        let path = format!("{dir}/in.ams");
        let ring = make_ring(&path);
        let len = std::fs::metadata(&path).unwrap().len() as usize;
        let refused =
            |f: &dyn Fn()| std::panic::catch_unwind(std::panic::AssertUnwindSafe(f)).is_err();
        assert!(refused(&|| {
            ring.u64_at(len - 4);
        }));
        assert!(refused(&|| {
            ring.u32_at(Shmhdr::Off_woff + 2);
        }));
        assert!(refused(&|| ring.copy_out(len - 2, &mut [0u8; 4])));
        assert!(refused(&|| ring.read_msg(
            0,
            ring.maxmsg - 4,
            &mut [0u8; 8]
        )));
        assert!(refused(&|| ring.write_msg(0, &vec![0u8; ring.maxmsg + 1])));
        ring.u32_at(len - 4);
        ring.read_msg(ring.mask, 0, &mut vec![0u8; ring.maxmsg]);
        std::fs::remove_dir_all(dir).unwrap();
    }

    // A message that declares itself longer than the ring's maximum is a
    // corrupt ring: the read stops in front of it and copies nothing.
    #[test]
    fn a_read_stops_at_a_message_longer_than_the_ring_allows() {
        let dir = test_dir("corrupt");
        let mut rd = reader(&dir);
        let mut header = [0u8; 8];
        header[4..].copy_from_slice(&(rd.ring.maxmsg as u32 + 64).to_le_bytes());
        rd.ring.write_msg(0, &header);
        rd.ring
            .u64_at(Shmhdr::Off_woff)
            .store(add_offset(0, rd.ring.maxmsg + 64), Ordering::SeqCst);
        assert_eq!(drain_ring(&mut rd, &mut [0u8; 256]), 0);
        assert!(!has_msg(&rd.ring, 0));
        std::fs::remove_dir_all(dir).unwrap();
    }

    // A park whose FIFO cannot be opened polls that once and tries again at
    // the next park, so an endpoint whose wake directory was briefly unusable
    // parks once it is usable again.
    #[test]
    fn a_failed_fifo_open_is_tried_again() {
        let dir = test_dir("retry");
        let wake_dir = format!("{dir}/x.wake");
        DirBuilder::new().mode(0o755).create(&wake_dir).unwrap();
        std::fs::set_permissions(
            &wake_dir,
            <std::fs::Permissions as std::os::unix::fs::PermissionsExt>::from_mode(0o755),
        )
        .unwrap();
        let park = OnceLock::new();
        let path = format!("{wake_dir}/f");
        assert!(park_fifo(&park, &path).is_none());
        std::fs::set_permissions(
            &wake_dir,
            <std::fs::Permissions as std::os::unix::fs::PermissionsExt>::from_mode(0o700),
        )
        .unwrap();
        assert!(park_fifo(&park, &path).is_some());
        std::fs::remove_dir_all(dir).unwrap();
    }

    // A wait shorter than a millisecond still waits, so a read near its
    // deadline does not spin through flag, fence and poll.
    #[test]
    fn a_sub_millisecond_poll_waits() {
        let dir = test_dir("submilli");
        let fifo = open_park_fifo(&format!("{dir}/x.wake/f")).unwrap();
        let start = Instant::now();
        assert!(!sys::poll_readable(&fifo, Duration::from_micros(300)).unwrap());
        assert!(start.elapsed() >= Duration::from_micros(300));
        std::fs::remove_dir_all(dir).unwrap();
    }

    // A ring whose maximum message cannot hold a header is refused at open,
    // not at its first read.
    #[test]
    fn open_refuses_a_maximum_message_below_a_header() {
        let dir = test_dir("smallmax");
        let path = format!("{dir}/in.ams");
        make_ring(&path);
        let mut bytes = std::fs::read(&path).unwrap();
        bytes[Shmhdr::Off_max_msg_size..Shmhdr::Off_max_msg_size + 4]
            .copy_from_slice(&4u32.to_le_bytes());
        std::fs::write(&path, bytes).unwrap();
        assert!(Ring::open(&path).is_err());
        std::fs::remove_dir_all(dir).unwrap();
    }
}
