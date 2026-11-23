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
// Source: rs/x2/src/admin.rs
//

//! The app's way to create streams and edit ACLs: [`Admin`] sends the cluster
//! commands that x2cli sends, `path -create` and `acl`, and reports each one's
//! verdict.

use std::error::Error;
use std::fmt;

use algo_lib::{Tuple, ssim_val};
use x2gen::Encode;
use x2gen::x2::{GUCmdOutputMsg, GUEndRequestMsg, RequestId, UGCmdMsg};

use crate::{Client, Event, Refusal};

/// Creates path entries and edits their ACLs with the cluster commands that
/// x2cli sends.  It runs in the loop beside the app, as txt/rule/sdk.md places
/// a type that keeps state for the app.  Each call sends one command through
/// [`Client::send`] under the request id the app picks, and returns at once.
/// The app hands every event to [`Admin::handle`], which returns the commands
/// that the event ended, each with the gateway's verdict.
///
/// A create of a name that is already there succeeds, so an app whose token
/// may create can create its streams on every `AuthOk`; a read-only token is
/// refused even then.  A lost connection ends every command in
/// flight with [`AdminFail::Lost`], since the gateway drops the answer with the
/// connection.
#[derive(Default)]
pub struct Admin {
    cmd: Vec<(RequestId, AdminCmd)>,
}

/// A command in flight: its line, the stderr text the gateway returned for it,
/// and the status of its x2rest.Cmdstat footer.
struct AdminCmd {
    line: String,
    stderr: String,
    status: i64,
}

/// A command that ended: its request id, and Ok or the failure that says why.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct AdminEnd {
    pub request_id: RequestId,
    pub result: Result<(), AdminFail>,
}

/// A command that the cluster refused.  `line` is the command line that Admin
/// sent, `status` the command's status, and `text` what the cluster printed on
/// stderr for it.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct AdminError {
    pub line: String,
    pub status: i64,
    pub text: String,
}

impl fmt::Display for AdminError {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        write!(
            f,
            "x2: {}: status {}: {}",
            self.line,
            self.status,
            self.text.trim()
        )
    }
}

impl Error for AdminError {}

/// Why a command failed.
#[derive(Debug, Clone, PartialEq, Eq)]
pub enum AdminFail {
    /// The cluster refused the command.
    Refused(AdminError),
    /// The connection was lost before the gateway answered.  The command may
    /// have run, and a create or an ACL edit is safe to send again.
    Lost,
}

impl fmt::Display for AdminFail {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        match self {
            AdminFail::Refused(e) => e.fmt(f),
            AdminFail::Lost => f.write_str("x2: the connection was lost before the command ended"),
        }
    }
}

impl Error for AdminFail {
    fn source(&self) -> Option<&(dyn Error + 'static)> {
        match self {
            AdminFail::Refused(e) => Some(e),
            AdminFail::Lost => None,
        }
    }
}

impl Admin {
    /// Returns an Admin that holds no command.
    pub fn new() -> Admin {
        Admin::default()
    }

    /// Creates the stream PATH, under request id ID.
    pub fn create_stream(
        &mut self,
        c: &mut Client,
        id: RequestId,
        path: &str,
    ) -> Result<(), Refusal> {
        self.send(c, id, format!("path {} -create", ssim_val(path)))
    }

    /// Creates the directory PATH, under request id ID.
    pub fn create_dir(&mut self, c: &mut Client, id: RequestId, path: &str) -> Result<(), Refusal> {
        self.send(c, id, format!("path {} -create -t:dir", ssim_val(path)))
    }

    /// Creates the directory PATH holding NPART partition streams, which a
    /// directory open reads as one partitioned stream, under request id ID.
    pub fn create_part(
        &mut self,
        c: &mut Client,
        id: RequestId,
        path: &str,
        npart: u32,
    ) -> Result<(), Refusal> {
        let line = format!("path {} -create -npart:{npart}", ssim_val(path));
        self.send(c, id, line)
    }

    /// Declares the index ADDR, a stream and its index name as <stream>:<index>,
    /// over each field of FIELDS, under request id ID.  A field of an app's
    /// message is <schemaid>/<field>, the id of its layout and the field's name.
    /// A keyed index is declared on a stream that holds no record yet.
    pub fn create_index(
        &mut self,
        c: &mut Client,
        id: RequestId,
        addr: &str,
        fields: &[&str],
    ) -> Result<(), Refusal> {
        let mut line = format!("index {} -create", ssim_val(addr));
        for f in fields {
            line.push_str(&format!(" -field:{}", ssim_val(f)));
        }
        self.send(c, id, line)
    }

    /// Sets the rule of principal USER on PATH to PERM, under request id ID.
    /// PERM adds bits with + and takes them away with -, as "+rw" or "-c".  A %
    /// in PATH names every entry the pattern matches.
    pub fn acl_add(
        &mut self,
        c: &mut Client,
        id: RequestId,
        path: &str,
        user: &str,
        perm: &str,
    ) -> Result<(), Refusal> {
        let rule = ssim_val(&format!("{user}:{perm}"));
        self.send(c, id, format!("acl {} -addperm:{rule}", ssim_val(path)))
    }

    /// Removes the rule of principal USER from PATH, under request id ID.
    pub fn acl_del(
        &mut self,
        c: &mut Client,
        id: RequestId,
        path: &str,
        user: &str,
    ) -> Result<(), Refusal> {
        let line = format!("acl {} -delperm:{}", ssim_val(path), ssim_val(user));
        self.send(c, id, line)
    }

    /// Sends LINE as a UGCmdMsg under ID, and holds the command until its
    /// GUEndRequestMsg.  A refused send holds nothing and returns the refusal,
    /// which is `in_use` when ID names a command that Admin already holds.
    fn send(&mut self, c: &mut Client, id: RequestId, line: String) -> Result<(), Refusal> {
        if self.cmd.iter().any(|(held, _)| *held == id) {
            return Err(Refusal {
                why: Refusal::why_in_use,
                seq: 0,
            });
        }
        let mut frame = Vec::new();
        UGCmdMsg {
            request_id: id,
            target_proc: Default::default(),
            payload: line.as_bytes(),
        }
        .encode_into(&mut frame);
        c.send(&frame)?;
        self.cmd.push((
            id,
            AdminCmd {
                line,
                stderr: String::new(),
                status: 0,
            },
        ));
        Ok(())
    }

    /// Reads EV and returns the commands it ended.  A GUCmdOutputMsg adds to
    /// its command's verdict, a GUEndRequestMsg ends the command, and
    /// Disconnected and Ended end every command in flight.
    pub fn handle(&mut self, ev: Event<'_>) -> Vec<AdminEnd> {
        let mut ret = Vec::new();
        match ev {
            Event::GwMsg(m) => self.gw_msg(m.msg, &mut ret),
            Event::Disconnected { .. } | Event::Ended(_) => {
                for (request_id, _) in self.cmd.drain(..) {
                    ret.push(AdminEnd {
                        request_id,
                        result: Err(AdminFail::Lost),
                    });
                }
            }
            _ => {}
        }
        ret
    }

    /// Reads the gateway message FRAME when it answers a held command, and
    /// appends the command to ENDED when the frame ends it.
    fn gw_msg(&mut self, frame: &[u8], ended: &mut Vec<AdminEnd>) {
        let Some(head) = frame.get(..4) else {
            return;
        };
        let typ = u32::from_le_bytes(head.try_into().unwrap());
        if typ == GUCmdOutputMsg::TYPE {
            if let Ok(out) = GUCmdOutputMsg::decode(frame)
                && let Some((_, cmd)) = self.cmd.iter_mut().find(|(id, _)| *id == out.request_id)
            {
                cmd.output(
                    &String::from_utf8_lossy(out.logcat),
                    &String::from_utf8_lossy(out.text),
                );
            }
        } else if typ == GUEndRequestMsg::TYPE
            && let Ok(end) = GUEndRequestMsg::decode(frame)
            && let Some(at) = self.cmd.iter().position(|(id, _)| *id == end.request_id)
        {
            let (request_id, cmd) = self.cmd.remove(at);
            ended.push(AdminEnd {
                request_id,
                result: cmd.verdict(),
            });
        }
    }
}

impl AdminCmd {
    /// Adds one GUCmdOutputMsg of log category LOGCAT and text TEXT to the
    /// command: stderr text is kept for the error, and the status of an
    /// x2rest.Cmdstat line on stdout is the command's verdict.
    fn output(&mut self, logcat: &str, text: &str) {
        match logcat {
            "stderr" => self.stderr.push_str(text),
            "stdout" => {
                for line in text.split('\n') {
                    let tup = Tuple::read(line);
                    if tup.head == "x2rest.Cmdstat" {
                        self.status = tup.get("status").parse().unwrap_or(-1);
                    }
                }
            }
            _ => {}
        }
    }

    /// Returns Ok for a command whose status is 0, and its AdminError
    /// otherwise.
    fn verdict(self) -> Result<(), AdminFail> {
        if self.status == 0 {
            Ok(())
        } else {
            Err(AdminFail::Refused(AdminError {
                line: self.line,
                status: self.status,
                text: self.stderr,
            }))
        }
    }
}
