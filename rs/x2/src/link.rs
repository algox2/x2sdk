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
// Source: rs/x2/src/link.rs
//

//! The transports a connection runs over, and the dial that makes one.
//!
//! A link is a TCP socket to a gateway's x2 port, or the shm pair x2sup gives a
//! native-api userproc.  Both carry the same frames, and both are used through
//! a shared reference: a reader thread reads one while a writer thread writes
//! it, and the loop shuts it down.

use std::io::{self, Read, Write};
use std::net::{Shutdown, TcpStream, ToSocketAddrs};
use std::time::Duration;

use x2gen::ams::{ProcId, Proctype};

use crate::Options;
use lib_ams::{ProcSpec, ShmPair, parse_proc_spec};

/// ETIMEDOUT, the errno whose text lib_x2cli prints for a dial that ran out of
/// time.
#[cfg(target_os = "macos")]
const ETIMEDOUT: i32 = 60;
#[cfg(not(target_os = "macos"))]
const ETIMEDOUT: i32 = 110;

/// Returns the text that lib_x2cli prints for the socket error E: the errno's
/// text as strerror spells it, and ETIMEDOUT's for a dial that ran out of
/// time.  An error with no errno prints as it is.
pub(crate) fn err_text(e: &io::Error) -> String {
    let code = match e.raw_os_error() {
        None if e.kind() == io::ErrorKind::TimedOut => ETIMEDOUT,
        None => return e.to_string(),
        Some(code) => code,
    };
    // std prints an errno as its strerror text and then the number
    let text = io::Error::from_raw_os_error(code).to_string();
    let suffix = format!(" (os error {code})");
    text.strip_suffix(&suffix).unwrap_or(&text).to_string()
}

/// Returns the text that lib_x2cli prints for a dial the x2cli library hung up
/// for its deadline.
pub(crate) fn timeout_text() -> String {
    err_text(&io::Error::from(io::ErrorKind::TimedOut))
}

/// What a dial reaches: the gateways' TCP ports, dialed in turn, or the shm
/// pair a `-proc:` spec names.
pub(crate) enum Target {
    Tcp {
        gw: Vec<String>,
        /// The time each address has to connect.
        timeout: Option<Duration>,
        dialer: Option<crate::Dialer>,
    },
    Shm(ProcSpec),
}

impl Target {
    /// Returns the target OPTS names, and the proc id the requests carry on
    /// it: the one x2sup pinned for a shm pair, else the one OPTS names, else
    /// x2write's.  A target that names no gateway, or a bad `-proc:` spec, is
    /// an error.
    pub(crate) fn of(opts: &Options) -> io::Result<(Target, ProcId)> {
        let default = opts.proc_id.unwrap_or_else(|| {
            let mut id = ProcId::default();
            id.set_proctype(Proctype::x2write.value);
            id
        });
        match &opts.proc {
            Some(spec) => {
                let spec = parse_proc_spec(spec)
                    .map_err(|e| io::Error::new(io::ErrorKind::InvalidInput, e))?;
                let id = spec.proc_id;
                Ok((Target::Shm(spec), id))
            }
            None if opts.gw.iter().all(|g| g.is_empty()) => Err(io::Error::new(
                io::ErrorKind::InvalidInput,
                "no gateway address",
            )),
            // an empty host dials this host, as the empty ip of a local
            // instance does in lib_x2cli
            None => Ok((
                Target::Tcp {
                    gw: opts
                        .gw
                        .iter()
                        .filter(|g| !g.is_empty())
                        .map(|g| match g.strip_prefix(':') {
                            Some(port) => format!("127.0.0.1:{port}"),
                            None => g.clone(),
                        })
                        .collect(),
                    timeout: opts.conn_timeout,
                    dialer: opts.dialer.clone(),
                },
                default,
            )),
        }
    }

    /// Returns the number of gateways the dials rotate over.
    pub(crate) fn ngw(&self) -> usize {
        match self {
            Target::Tcp { gw, .. } => gw.len(),
            Target::Shm(_) => 1,
        }
    }

    /// Returns the address a dial of gateway GW of the rotation reaches,
    /// host:port, and an empty one for a shm pair.
    pub(crate) fn addr(&self, gw: usize) -> &str {
        match self {
            Target::Tcp { gw: addrs, .. } => addrs[gw % addrs.len()].as_str(),
            Target::Shm(_) => "",
        }
    }

    /// Returns a new link to gateway GW of the rotation, or the text of why
    /// the dial failed (err_text).  A TCP dial goes through the dialer hook
    /// when there is one, and otherwise tries each address the name resolves
    /// to, each within the timeout when there is one.
    pub(crate) fn dial(&self, gw: usize) -> Result<Link, String> {
        let text = |e: io::Error| err_text(&e);
        match self {
            Target::Shm(spec) => Ok(Link::Shm(Box::new(ShmPair::open(spec).map_err(text)?))),
            Target::Tcp {
                timeout, dialer, ..
            } => {
                let addr = self.addr(gw);
                let sock = match (dialer, timeout) {
                    (Some(d), _) => d(addr),
                    (None, None) => connect_v4(addr),
                    (None, Some(t)) => connect_timeout(addr, *t),
                }
                .map_err(text)?;
                sock.set_nodelay(true).map_err(text)?;
                Ok(Link::Tcp(sock))
            }
        }
    }
}

/// Returns the IPv4 addresses ADDR resolves to, as lib_x2cli resolves a
/// gateway address, so a loopback name (localhost) reaches 127.0.0.1, the
/// address the instance judge took for the instance's gateway, and never an
/// [::1] socket another account may bind.
fn ipv4_addrs(addr: &str) -> io::Result<Vec<std::net::SocketAddr>> {
    Ok(addr.to_socket_addrs()?.filter(|a| a.is_ipv4()).collect())
}

/// Connects to ADDR, trying each IPv4 address it resolves to (ipv4_addrs),
/// and returns the first socket that connects, or the last failure.
fn connect_v4(addr: &str) -> io::Result<TcpStream> {
    let mut last = io::Error::new(io::ErrorKind::NotFound, "no IPv4 address to connect to");
    for a in ipv4_addrs(addr)? {
        match TcpStream::connect(a) {
            Ok(sock) => return Ok(sock),
            Err(e) => last = e,
        }
    }
    Err(last)
}

/// Connects to ADDR, trying each IPv4 address it resolves to (ipv4_addrs)
/// within TIMEOUT, and returns the first socket that connects, or the last
/// failure.
fn connect_timeout(addr: &str, timeout: Duration) -> io::Result<TcpStream> {
    let mut last = io::Error::new(io::ErrorKind::NotFound, "no IPv4 address to connect to");
    for a in ipv4_addrs(addr)? {
        match TcpStream::connect_timeout(&a, timeout) {
            Ok(sock) => return Ok(sock),
            Err(e) => last = e,
        }
    }
    Err(last)
}

/// One connection's transport.
pub(crate) enum Link {
    Tcp(TcpStream),
    Shm(Box<ShmPair>),
}

impl Link {
    /// Reads into BUF and returns the bytes read, zero at end of file.  A read
    /// of a shm pair with nothing to deliver gives up after a poll period with
    /// WouldBlock, so its reader thread sees a close.
    pub(crate) fn read(&self, buf: &mut [u8]) -> io::Result<usize> {
        match self {
            Link::Tcp(sock) => (&*sock).read(buf),
            Link::Shm(pair) => pair.read(buf),
        }
    }

    /// Writes all of BUF, which holds whole frames, waiting as long as the peer
    /// takes.  A shutdown of the link ends the wait.
    pub(crate) fn write_all(&self, buf: &[u8]) -> io::Result<()> {
        match self {
            Link::Tcp(sock) => (&*sock).write_all(buf),
            Link::Shm(pair) => pair.write(buf),
        }
    }

    /// Ends the link, so a read or a write in progress returns.
    pub(crate) fn shutdown(&self) {
        match self {
            Link::Tcp(sock) => {
                let _ = sock.shutdown(Shutdown::Both);
            }
            Link::Shm(pair) => pair.close(),
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::net::TcpListener;

    /// Listens on [::1] alone, at a port 127.0.0.1 leaves closed, and dials
    /// localhost at that port with connect_v4 and connect_timeout.  Checks that
    /// both dials are refused and the [::1] socket accepts nothing: a loopback
    /// name reaches 127.0.0.1 alone, the address the instance judge took for
    /// the instance's gateway.
    #[test]
    fn dial_loopback_ipv4() {
        let v6 = match TcpListener::bind("[::1]:0") {
            Ok(l) => l,
            Err(_) => return,
        };
        let port = v6.local_addr().unwrap().port();
        v6.set_nonblocking(true).unwrap();
        let addr = format!("localhost:{port}");
        assert!(
            connect_v4(&addr).is_err(),
            "connect_v4 {addr} connected; want a refused IPv4 dial"
        );
        assert!(
            connect_timeout(&addr, Duration::from_secs(1)).is_err(),
            "connect_timeout {addr} connected"
        );
        assert!(
            v6.accept().is_err(),
            "the [::1] socket accepted a dial of {addr}"
        );
    }
}
