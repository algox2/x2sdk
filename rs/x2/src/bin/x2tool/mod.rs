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
// Source: rs/x2/src/bin/x2tool/mod.rs
//

//! What the Rust x2read and x2write share with the C++ ones, so that a test can
//! run either with the same command line.
//!
//! The command line is amc's: an option is `-name:value`, a bare `-name` sets a
//! flag, and an argument without a leading dash fills the positional option.  A
//! tool names the options it takes, and [`parse`] refuses any other, so a
//! command line the Rust tool does not carry out fails at once.  The diagnostic
//! options every amc tool takes (`-verbose`, `-debug`, `-trace`) are taken and
//! ignored.
//!
//! A gateway is named as lib_x2cli names one.  A node index ("0"), or a node and
//! a gateway ("1-3"), resolves through the port variables of the local
//! instance, which the tool reads from the instance's own files.  A policy word
//! (random, first, lb, home) stands for every gateway node of the instance, and
//! any other name is a host:port.
//!
//! A tool prints the lines that lib_x2cli prints about a C++ tool's
//! connection ([`ConnLog`]), from the transport facts that the loop puts on
//! its events.

use std::collections::HashMap;
#[cfg(target_os = "macos")]
use std::ffi::c_int;
use std::io::{self, BufRead, Write};
use std::os::unix::net::UnixStream;
use std::time::Duration;

use algo_lib::{Tuple, keyval, ssim_val};
use x2::{Client, Event, Input};
use x2gen::ams::{ProcId, Proctype};
use x2gen::x2::{Closereason, Reason, Refusal, StreamId};

/// A parsed command line: the value of each option given, by name, and the
/// positional arguments in order.
pub struct Cmdline {
    opt: HashMap<String, String>,
    pub pos: Vec<String>,
}

/// Returns ARGS, the arguments after the program name, read against KNOWN, the
/// names of the options the tool takes.  A bare `-name` reads as `-name:Y`.  An
/// option outside KNOWN is an error.
pub fn parse(args: impl Iterator<Item = String>, known: &[&str]) -> Result<Cmdline, String> {
    // every amc tool takes the diagnostic options of algo_lib, and a parent
    // passes its own on to the tools it starts, so they come with any command
    // line, with -v and -d as their aliases; they change what a C++ tool logs,
    // and nothing it does
    let diag = ["verbose", "v", "debug", "d", "trace"];
    let mut ret = Cmdline {
        opt: HashMap::new(),
        pos: Vec::new(),
    };
    for a in args {
        let Some(rest) = a.strip_prefix('-').filter(|r| !r.is_empty()) else {
            ret.pos.push(a);
            continue;
        };
        let (name, value) = rest.split_once(':').unwrap_or((rest, "Y"));
        if !known.contains(&name) && !diag.contains(&name) {
            return Err(format!("unknown option -{name}"));
        }
        let value = match ret.opt.get(name) {
            // the one list option the tools take: -stream may repeat
            Some(prev) if name == "stream" => format!("{prev}\n{value}"),
            _ => value.to_string(),
        };
        ret.opt.insert(name.to_string(), value);
    }
    Ok(ret)
}

impl Cmdline {
    /// Returns option NAME, or DFLT when the command line leaves it out.
    pub fn str(&self, name: &str, dflt: &str) -> String {
        self.opt.get(name).map_or(dflt, |v| v.as_str()).to_string()
    }

    /// Returns every value of the list option NAME, in order.
    pub fn list(&self, name: &str) -> Vec<String> {
        self.opt
            .get(name)
            .map(|v| v.split('\n').map(str::to_string).collect())
            .unwrap_or_default()
    }

    /// Returns option NAME as an integer, or DFLT when the command line leaves
    /// it out.
    pub fn int(&self, name: &str, dflt: i64) -> Result<i64, String> {
        match self.opt.get(name) {
            None => Ok(dflt),
            Some(v) => v
                .parse()
                .map_err(|_| format!("-{name}:{v} is not an integer")),
        }
    }

    /// Returns option NAME as a number of seconds, or DFLT when the command
    /// line leaves it out.  A negative or infinite time is an error.
    pub fn secs(&self, name: &str, dflt: f64) -> Result<Duration, String> {
        let v = self.opt.get(name).map_or(Ok(dflt), |v| {
            v.parse::<f64>()
                .map_err(|_| format!("-{name}:{v} is not a number"))
        })?;
        Duration::try_from_secs_f64(v).map_err(|_| format!("-{name}:{v} is not a time"))
    }

    /// Returns flag NAME, false when the command line leaves it out.  The values
    /// amc writes and reads are Y, N, true, false, 1 and 0.
    pub fn flag(&self, name: &str) -> Result<bool, String> {
        match self.opt.get(name).map(String::as_str) {
            None | Some("N" | "false" | "0") => Ok(false),
            Some("Y" | "true" | "1") => Ok(true),
            Some(v) => Err(format!("-{name}:{v} is not a flag value")),
        }
    }

    /// Returns the flag NAME, or DFLT when the command line does not name it.
    pub fn flag_or(&self, name: &str, dflt: bool) -> Result<bool, String> {
        if self.opt.contains_key(name) {
            self.flag(name)
        } else {
            Ok(dflt)
        }
    }
}

/// Returns the port variables of the local instance, by name.  An
/// instance-less run returns none.
fn port_vars() -> HashMap<String, String> {
    instance_vars(false)
}

/// The program that answers account lookups through NSS.
const GETENT: &str = "getent";

/// Returns the rows the program PROG (getent) prints for ARGS, each split at
/// its colons, read once per process and kept by program and arguments: a
/// walk to `/` judges many directories, and each would ask again.  A host with
/// no getent prints none.
fn getent_rows(prog: &str, args: &[&str]) -> Vec<Vec<String>> {
    static CACHE: std::sync::OnceLock<std::sync::Mutex<HashMap<String, Vec<Vec<String>>>>> =
        std::sync::OnceLock::new();
    let key = format!("{prog} {}", args.join(" "));
    let cache = CACHE.get_or_init(|| std::sync::Mutex::new(HashMap::new()));
    let mut cache = cache.lock().unwrap_or_else(|e| e.into_inner());
    cache
        .entry(key)
        .or_insert_with(|| {
            let out = std::process::Command::new(prog)
                .args(args)
                .output()
                .map(|o| o.stdout)
                .unwrap_or_default();
            String::from_utf8_lossy(&out)
                .lines()
                .filter(|l| !l.is_empty() && !l.starts_with('#'))
                .map(|l| l.split(':').map(str::to_string).collect())
                .collect()
        })
        .clone()
}

/// Returns every row of the account database DB (passwd, group) that the
/// system's account lookup (NSS) enumerates, through PROG: the standard
/// library enumerates no account.  A directory service (sssd, winbind)
/// enumerates none of its accounts by default, so only the test that no other
/// account holds a group reads this list.
fn account_rows(prog: &str, db: &str) -> Vec<Vec<String>> {
    getent_rows(prog, &[db])
}

/// Returns the row of the account database DB (passwd, group) whose number is
/// ID, looked up through PROG as getpwuid and getgrgid look it up through NSS,
/// a directory service's account included.
fn account_entry(prog: &str, db: &str, id: u32) -> Option<Vec<String>> {
    getent_rows(prog, &[db, &id.to_string()]).into_iter().next()
}

/// Returns field I of the account row ROW as a number, or None.
fn field(row: &[String], i: usize) -> Option<u32> {
    row.get(i).and_then(|f| f.parse().ok())
}

/// Returns whether GID, named GROUP_NAME, is the private group of the owner
/// OWNER_NAME, whose primary group is OWNER_GID: GID is that primary group, it
/// carries the owner's name, MEMBERS (the group's listed member names) names
/// nobody but the owner, and OTHER_GIDS (the primary gid of every other
/// account) does not hold GID.  A group write bit for such a group lets no
/// other account write.  The name test stands in for a directory service's
/// accounts, which the lookup does not list (lib_x2cli PrivateGroupRuleQ).
fn private_group_rule_q(
    gid: u32,
    group_name: &str,
    owner_gid: u32,
    owner_name: &str,
    members: &[String],
    other_gids: &[u32],
) -> bool {
    gid == owner_gid
        && group_name == owner_name
        && members.iter().all(|m| m == owner_name)
        && !other_gids.contains(&gid)
}

/// Returns whether GID is the effective user's private group
/// (`private_group_rule_q`), judged on the user's and the group's entries,
/// looked up by number (`account_entry`), on the group's member list, and on
/// the primary group of every other account the account lookup lists
/// (lib_x2cli PrivateGroupQ).
fn private_group_q(gid: u32) -> bool {
    private_group_with_q(GETENT, gid)
}

/// Returns `private_group_q` of GID, with the accounts read through PROG.
fn private_group_with_q(prog: &str, gid: u32) -> bool {
    let euid = geteuid_now();
    let passwd = account_rows(prog, "passwd");
    let me = account_entry(prog, "passwd", euid);
    let me = me.as_ref();
    // a gid that more than one group name maps to is no private group
    // (lib_x2cli GroupEntryN), whichever entry a lookup returns
    let ngrp = account_rows(prog, "group")
        .iter()
        .filter(|r| field(r, 2) == Some(gid))
        .count();
    let grp = if ngrp > 1 {
        None
    } else {
        account_entry(prog, "group", gid)
    };
    let members: Vec<String> = grp
        .as_ref()
        .and_then(|g| g.get(3))
        .map(|m| {
            m.split(',')
                .filter(|s| !s.is_empty())
                .map(str::to_string)
                .collect()
        })
        .unwrap_or_default();
    let others: Vec<u32> = passwd
        .iter()
        .filter(|r| field(r, 2) != Some(euid))
        .filter_map(|r| field(r, 3))
        .collect();
    match (me, grp) {
        (Some(me), Some(g)) => private_group_rule_q(
            gid,
            &g[0],
            field(me, 3).unwrap_or(u32::MAX),
            &me[0],
            &members,
            &others,
        ),
        _ => false,
    }
}

/// Returns the effective uid of the process.
fn geteuid_now() -> u32 {
    // SAFETY: geteuid reads the process's credentials and cannot fail
    unsafe { geteuid() }
}

/// Whether this platform reads a path's POSIX access ACL.  Off Linux (macOS
/// keeps ACLs of its own form) `path_refusal` refuses every group write bit
/// with the chmod remedy, as the TypeScript and Java ports do.
const ACL_READ: bool = cfg!(target_os = "linux");

/// The errno values an ACL probe reads (no libc crate is linked).
const ENOENT: i32 = 2;
#[cfg(target_os = "linux")]
const ENODATA: i32 = 61;
#[cfg(target_os = "linux")]
const ENOTSUP: i32 = 95;
#[cfg(target_os = "macos")]
const ENOATTR: i32 = 93;
#[cfg(target_os = "macos")]
const ENOTSUP: i32 = 45;
#[cfg(target_os = "macos")]
const EOPNOTSUPP: i32 = 102;

/// Returns whether ERR, the errno of a failed probe for an ACL, says the path
/// carries none: the attribute is absent (ENODATA or ENOATTR, ENOENT) or the
/// file system keeps no such attribute (ENOTSUP, EOPNOTSUPP).  Any other error
/// (EACCES from an NFSv4 server that denies READ_ACL, EIO) leaves an entry
/// granting write possible (lib_x2cli AclAbsentErrQ).
#[cfg(target_os = "linux")]
fn acl_absent_err(err: i32) -> bool {
    err == ENODATA || err == ENOENT || err == ENOTSUP
}

#[cfg(target_os = "macos")]
fn acl_absent_err(err: i32) -> bool {
    err == ENOATTR || err == ENOENT || err == ENOTSUP || err == EOPNOTSUPP
}

#[cfg(not(any(target_os = "linux", target_os = "macos")))]
fn acl_absent_err(err: i32) -> bool {
    err == ENOENT
}

/// Returns the errno of the last failed call.
fn last_errno() -> i32 {
    std::io::Error::last_os_error().raw_os_error().unwrap_or(0)
}

/// Returns 1 when PATH carries the extended attribute NAME, with a value or an
/// empty one, 0 when it does not (`acl_absent_err`), and -1 when the probe
/// failed otherwise.
#[cfg(target_os = "linux")]
fn xattr_probe(path: &std::path::Path, name: &str) -> i32 {
    use std::os::unix::ffi::OsStrExt;
    let (Ok(cpath), Ok(cname)) = (
        std::ffi::CString::new(path.as_os_str().as_bytes()),
        std::ffi::CString::new(name),
    ) else {
        return -1;
    };
    // SAFETY: both names are NUL-terminated, and a null value with size 0
    // asks for the attribute's length only
    let n = unsafe { getxattr(cpath.as_ptr(), cname.as_ptr(), std::ptr::null_mut(), 0) };
    if n >= 0 {
        1
    } else if acl_absent_err(last_errno()) {
        0
    } else {
        -1
    }
}

/// Returns 1 when PATH carries a POSIX access ACL (system.posix_acl_access),
/// 0 when it carries none, and -1 when the probe failed (`xattr_probe`).  Off
/// Linux it is not read (`ACL_READ`), and the answer is 0.
#[cfg(target_os = "linux")]
fn acl_probe(path: &std::path::Path) -> i32 {
    xattr_probe(path, "system.posix_acl_access")
}

#[cfg(not(target_os = "linux"))]
fn acl_probe(_path: &std::path::Path) -> i32 {
    0
}

/// Returns 1 when PATH carries an ACL of a form the judge reads no entry of,
/// which may grant write whatever the mode says (lib_x2cli ForeignAclProbe): an
/// NFSv4 ACL (system.nfs4_acl, or system.nfs4_acl_xdr on ZFS with
/// acltype=nfsv4) or a rich ACL (system.richacl); 0 when it carries none; -1
/// when a probe failed and none was found.
#[cfg(target_os = "linux")]
fn foreign_acl_probe(path: &std::path::Path) -> i32 {
    let probes: Vec<i32> = ["system.nfs4_acl", "system.nfs4_acl_xdr", "system.richacl"]
        .iter()
        .map(|n| xattr_probe(path, n))
        .collect();
    if probes.contains(&1) {
        1
    } else if probes.contains(&-1) {
        -1
    } else {
        0
    }
}

/// Returns 1 when PATH, followed through a link as stat follows it, carries a
/// macOS extended ACL (chmod +a) entry that allows any account, the owner's
/// included, to write it: to write or append, delete it or a child, change the ACL
/// or take ownership (lib_x2cli ForeignAclProbe, with the same calls); 0 when
/// it carries none, since a deny entry only narrows what the mode grants; -1
/// when the read failed otherwise.  An entry whose fields do not read counts as
/// one that allows.
#[cfg(target_os = "macos")]
fn foreign_acl_probe(path: &std::path::Path) -> i32 {
    use std::os::unix::ffi::OsStrExt;
    let Ok(cpath) = std::ffi::CString::new(path.as_os_str().as_bytes()) else {
        return -1;
    };
    // SAFETY: the path is NUL-terminated, every out pointer outlives its call,
    // and the ACL the library returns is freed once
    unsafe {
        let acl = acl_get_file(cpath.as_ptr(), ACL_TYPE_EXTENDED);
        let mut ret = if !acl.is_null() || acl_absent_err(last_errno()) {
            0
        } else {
            -1
        };
        let mut entry: *mut std::ffi::c_void = std::ptr::null_mut();
        let mut id = ACL_FIRST_ENTRY;
        while !acl.is_null() && ret == 0 && acl_get_entry(acl, id, &mut entry) == 0 {
            id = ACL_NEXT_ENTRY;
            let mut tag: c_int = 0;
            let mut perms: *mut std::ffi::c_void = std::ptr::null_mut();
            let allow = acl_get_tag_type(entry, &mut tag) != 0 || tag != ACL_EXTENDED_DENY;
            let write = acl_get_permset(entry, &mut perms) != 0
                || ACL_WRITE_RIGHTS
                    .iter()
                    .any(|&r| acl_get_perm_np(perms, r) == 1);
            if allow && write {
                ret = 1;
            }
        }
        if !acl.is_null() {
            acl_free(acl);
        }
        ret
    }
}

/// Off Linux and macOS no ACL of another form is read: every group write bit
/// is refused (`ACL_READ`).
#[cfg(not(any(target_os = "linux", target_os = "macos")))]
fn foreign_acl_probe(_path: &std::path::Path) -> i32 {
    0
}

/// Returns why the file or directory PATH may hold what another account
/// wrote, or an empty string when no other account may write it (lib_x2cli
/// PathRefusal): its owner is the effective user or root, other users have no
/// write bit, and a group write bit is allowed only for the user's private
/// group (`private_group_q`) and only with no access ACL (`acl_probe`); off
/// Linux (`ACL_READ`) every group write bit is refused.  A path whose ACL a
/// probe could not read is refused.  The reason names the remedy.
fn path_refusal(path: impl AsRef<std::path::Path>) -> String {
    use std::os::unix::fs::MetadataExt;
    let path = path.as_ref();
    let euid = geteuid_now();
    match std::fs::metadata(path) {
        Err(_) => "it is missing".to_string(),
        Ok(st) if st.uid() != euid && st.uid() != 0 => {
            let owner = account_entry(GETENT, "passwd", st.uid())
                .map(|r| r[0].clone())
                .unwrap_or_else(|| format!("uid {}", st.uid()));
            format!(
                "another account owns it ({owner}); name the instance with X2INITDIR"
            )
        }
        Ok(_) if foreign_acl_probe(path) == 1 => {
            "an ACL lets another account write it, or is an NFSv4 or rich ACL, whose entries this judge does not read; name the instance with X2INITDIR".to_string()
        }
        // an ACL the probe could not read may hold an entry granting write
        Ok(st) if foreign_acl_probe(path) == -1 || (st.mode() & 0o020 != 0 && acl_probe(path) == -1) => {
            "its ACL could not be read, and it may let another account write it; name the instance with X2INITDIR".to_string()
        }
        // under an access ACL the group bits show the ACL's mask, so a group
        // write bit says a named user or group may write, whatever the owning
        // group is
        Ok(st) if st.mode() & 0o020 != 0 && acl_probe(path) == 1 => {
            let full = std::path::absolute(path)
                .unwrap_or_else(|_| path.to_path_buf())
                .display()
                .to_string();
            format!(
                "a POSIX ACL may let another account write it; run setfacl -b {full}, or name the instance with X2INITDIR"
            )
        }
        Ok(st)
            if st.mode() & 0o002 != 0
                || (st.mode() & 0o020 != 0 && (!ACL_READ || !private_group_q(st.gid()))) =>
        {
            let full = std::path::absolute(path)
                .unwrap_or_else(|_| path.to_path_buf())
                .display()
                .to_string();
            format!(
                "another account may write it; run chmod g-w,o-w {full}, or name the instance with X2INITDIR"
            )
        }
        Ok(_) => String::new(),
    }
}

/// Returns whether no other account may write PATH (`path_refusal`).
fn own_path_q(path: impl AsRef<std::path::Path>) -> bool {
    path_refusal(path).is_empty()
}

/// Returns PATH resolved to its physical form, absolute with every symlink
/// followed, or an empty string when it is missing (lib_x2cli RealPath).
fn real_path(path: &str) -> String {
    std::fs::canonicalize(path)
        .map(|p| p.display().to_string())
        .unwrap_or_default()
}

/// Returns whether DIR is a sticky directory owned by the effective user or
/// root, which lets another account rename only its own entries.
fn sticky_trust_q(dir: &std::path::Path) -> bool {
    use std::os::unix::fs::MetadataExt;
    let euid = geteuid_now();
    std::fs::metadata(dir)
        .is_ok_and(|m| m.mode() & 0o1000 != 0 && (m.uid() == euid || m.uid() == 0))
}

/// Returns whether no other account may replace ENTRY, a name in the
/// directory DIR (lib_x2cli LookupOwnQ): no other account may write DIR, or
/// DIR is a trusted sticky directory and ENTRY, as lstat sees it, is owned by
/// the effective user or root.
fn lookup_own_q(dir: &std::path::Path, entry: &std::path::Path) -> bool {
    use std::os::unix::fs::MetadataExt;
    let euid = geteuid_now();
    let entry_own = std::fs::symlink_metadata(entry).is_ok_and(|m| m.uid() == euid || m.uid() == 0);
    (sticky_trust_q(dir) && entry_own) || own_path_q(dir)
}

/// Returns the first directory the kernel looks a name up in while it
/// resolves PATH that lets another account replace that name, or an empty
/// string when none does (lib_x2cli LinkWalkRefusedPath).  The walk resolves
/// PATH as the kernel does, from / (a relative PATH from the physical working
/// directory), one name at a time, and judges each directory it looks a name
/// up in: every directory on PATH, and at every link of a chain, the
/// directories on the way to where that link leads, the directories holding
/// the intermediate links included.  A name refused in a trusted sticky
/// directory is another account's entry, and the walk returns the entry, so
/// the refusal never names a shared sticky directory such as /tmp.  A walk
/// that meets more than 40 links returns the link it stopped at.  The walk
/// carries each name as the kernel's bytes, so a link target that is not
/// UTF-8 leads where the kernel leads; a link whose target it cannot read is
/// refused, and so is a relative PATH when the working directory cannot be
/// found, since PATH judged from / would judge another tree than a read
/// reaches.  The refusal is printed lossily.
fn link_walk_refused_path(path: &str) -> String {
    use std::ffi::OsStr;
    use std::os::unix::ffi::{OsStrExt, OsStringExt};
    use std::path::{Path, PathBuf};
    let mut refused: Option<PathBuf> = None;
    let mut cur = PathBuf::from("/");
    let mut rest: Vec<u8> = if path.starts_with('/') {
        path.as_bytes().to_vec()
    } else {
        match std::env::current_dir() {
            Ok(wd) => [
                wd.into_os_string().into_vec(),
                b"/".to_vec(),
                path.as_bytes().to_vec(),
            ]
            .concat(),
            Err(_) => {
                refused = Some(PathBuf::from("."));
                Vec::new()
            }
        }
    };
    let mut nlink = 0;
    while !rest.is_empty() && refused.is_none() {
        let (name, next) = match rest.iter().position(|&c| c == b'/') {
            Some(i) => (rest[..i].to_vec(), rest[i + 1..].to_vec()),
            None => (std::mem::take(&mut rest), Vec::new()),
        };
        rest = next;
        let entry = cur.join(OsStr::from_bytes(&name));
        let meta = std::fs::symlink_metadata(&entry);
        let link = meta.as_ref().is_ok_and(|m| m.file_type().is_symlink());
        if name.is_empty() || name == b"." {
            // names the directory the walk is in
        } else if name == b".." {
            cur = cur
                .parent()
                .map(Path::to_path_buf)
                .unwrap_or_else(|| PathBuf::from("/"));
        } else if !lookup_own_q(&cur, &entry) {
            refused = Some(if sticky_trust_q(&cur) {
                entry
            } else {
                cur.clone()
            });
        } else if meta.is_err() {
            rest.clear();
        } else if link && nlink >= 40 {
            refused = Some(entry);
        } else if link {
            nlink += 1;
            match std::fs::read_link(&entry) {
                Ok(target) => {
                    let target = target.into_os_string().into_vec();
                    if target.first() == Some(&b'/') {
                        cur = PathBuf::from("/");
                    }
                    rest = [target, b"/".to_vec(), rest].concat();
                }
                Err(_) => refused = Some(entry),
            }
        } else {
            cur = entry;
        }
    }
    refused.map(|p| p.display().to_string()).unwrap_or_default()
}

/// Returns whether PATH names a directory, or with FILE a regular file.
fn kind_q(path: &str, file: bool) -> bool {
    std::fs::metadata(path).is_ok_and(|m| if file { m.is_file() } else { m.is_dir() })
}

/// Returns PATH when another account may write where it leads
/// (`own_path_q`), else the first directory on the way there, at every link of
/// the chain, that lets another account replace a name in it
/// (`link_walk_refused_path`), else an empty string (lib_x2cli
/// PathOrAncestorRefused).
fn path_or_ancestor_refused(path: &str) -> String {
    if own_path_q(path) {
        link_walk_refused_path(path)
    } else {
        path.to_string()
    }
}

/// Returns the first path an instance in DIR is read from that another
/// account may write, or an empty string when none is (lib_x2cli
/// InstanceRefusedPath): DIR, DIR/data, DIR/data/atfdb, and each of var.ssim
/// and token.ssim that exists there, each with every directory above where it
/// leads (`path_or_ancestor_refused`).
fn instance_refused_path(dir: &str) -> String {
    let data = format!("{dir}/data");
    let atfdb = format!("{data}/atfdb");
    let var = format!("{atfdb}/var.ssim");
    let token = format!("{atfdb}/token.ssim");
    let mut ret = path_or_ancestor_refused(dir);
    for (path, file) in [
        (&data, false),
        (&atfdb, false),
        (&var, true),
        (&token, true),
    ] {
        if ret.is_empty() && kind_q(path, file) {
            ret = path_or_ancestor_refused(path);
        }
    }
    ret
}

/// Returns the directory of the local instance, found as lib_x2cli finds it
/// (GetInitdir): `$X2INITDIR`, else the path in the `temp/x2dir` pointer file,
/// which x2sup -temp writes, else the current directory, which is where a
/// deployed instance runs its tools.  The instance's files name the gateway
/// the tool sends its token to, so the two cases that read the working
/// directory take an instance only when no other account may write a path it
/// is read from: the working directory and every directory above it, the
/// pointer and temp/, each with every directory above where it leads, and the
/// instance's paths (`instance_refused_path`).  The
/// pointer's directory is returned resolved (`real_path`), the path the test
/// judged.  A refused
/// instance is no instance, and the return is empty; when the refused
/// directory holds an instance, stderr gets lib_x2cli's instance_refused line
/// naming the path and the remedy.
fn initdir() -> String {
    let ret = std::env::var("X2INITDIR").unwrap_or_default();
    if !ret.is_empty() {
        return ret;
    }
    let pointer = kind_q("temp/x2dir", true);
    let mut refused = if !pointer {
        String::new()
    } else if !own_path_q(".") {
        ".".to_string()
    } else {
        link_walk_refused_path(".")
    };
    // temp and the pointer are judged where they lead, with every directory
    // above, as an instance file is: either may be a link
    if pointer && refused.is_empty() {
        refused = path_or_ancestor_refused("temp");
    }
    if pointer && refused.is_empty() {
        refused = path_or_ancestor_refused("temp/x2dir");
    }
    let found = if !pointer {
        ".".to_string()
    } else if refused.is_empty() {
        let named = std::fs::read_to_string("temp/x2dir")
            .unwrap_or_default()
            .trim()
            .to_string();
        let real = if named.is_empty() {
            String::new()
        } else {
            real_path(&named)
        };
        if !named.is_empty() && real.is_empty() {
            refused = named;
        }
        real
    } else {
        String::new()
    };
    if refused.is_empty() && !found.is_empty() {
        refused = instance_refused_path(&found);
    }
    if refused.is_empty() {
        return found;
    }
    // a refused directory says why only when it holds an instance
    if pointer || kind_q("data/atfdb/var.ssim", true) {
        let (path, comment) = (
            keyval("path", &refused),
            keyval("comment", &path_refusal(&refused)),
        );
        eprintln!("lib_x2cli.instance_refused{path}{comment}");
    }
    String::new()
}

/// Returns the variables of the local instance, by name, as x2cfg prints
/// them.  See `instance_vars_in`.
fn instance_vars(token: bool) -> HashMap<String, String> {
    instance_vars_in(&initdir(), token)
}

/// Returns the variables of the instance in directory DIR, by name, as x2cfg
/// prints them: the port variables and the cluster's name (x2env) from
/// `data/atfdb/var.ssim`, and initdir, DIR itself, when the file holds any.
/// With TOKEN it adds each principal's token from `data/atfdb/token.ssim` as
/// `x2token_<user>`.  A directory with no instance, and an empty DIR, which
/// names no instance (`initdir`), return none.
fn instance_vars_in(dir: &str, token: bool) -> HashMap<String, String> {
    let mut ret = HashMap::new();
    if dir.is_empty() {
        return ret;
    }
    for t in read_instance_file(&format!("{dir}/data/atfdb/var.ssim"), "atfdb.var") {
        if !t.get("var").is_empty() {
            ret.insert(t.get("var").to_string(), t.get("value").to_string());
        }
    }
    if !ret.is_empty() {
        ret.insert("initdir".to_string(), dir.to_string());
    }
    if token {
        for t in read_instance_file(&format!("{dir}/data/atfdb/token.ssim"), "x2db.token") {
            if !t.get("user").is_empty() {
                ret.insert(
                    format!("x2token_{}", t.get("user")),
                    t.get("token").to_string(),
                );
            }
        }
    }
    ret
}

/// Returns the tuples of the file PATH whose head is HEAD.  A file that is
/// absent or unreadable holds none, as lib_x2cli reads one, so every client
/// sees the same instance.
fn read_instance_file(path: &str, head: &str) -> Vec<Tuple> {
    std::fs::read_to_string(path)
        .unwrap_or_default()
        .lines()
        .map(Tuple::read)
        .filter(|t| t.head == head)
        .collect()
}

/// Returns whether NAME is a node index or a node and a gateway: digits with at
/// most one dash.
fn short_q(name: &str) -> bool {
    !name.is_empty()
        && name.chars().all(|c| c.is_ascii_digit() || c == '-')
        && name.matches('-').count() <= 1
}

/// Returns the host:port of the gateway NAME, a node index or a node and a
/// gateway, from the port variables VARS.  A variable counts when x2cfg prints
/// it, as lib_x2cli counts one, and the empty ip of a local instance stands for
/// 0.0.0.0, which reaches this host.  A gateway that serves the x2 framing on a
/// unix-domain socket alone is an error, since the Rust client dials TCP.
fn resolve_short(name: &str, vars: &HashMap<String, String>) -> Result<String, String> {
    let (node, proc) = name.split_once('-').unwrap_or((name, "0"));
    let key = format!("x2{node}{proc}");
    // the address on the ext plane comes first, as the C++ tools ask lib_x2cli
    // for that plane, and the plain one serves when there is none
    let ip = vars
        .get(&format!("{key}netextip"))
        .or_else(|| vars.get(&format!("{key}ip")));
    match (ip, vars.get(&format!("{key}port"))) {
        (Some(ip), Some(port)) if ip.is_empty() => Ok(format!("0.0.0.0:{port}")),
        (Some(ip), Some(port)) => Ok(format!("{ip}:{port}")),
        _ if vars.contains_key(&format!("x2l{node}{proc}path")) => Err(format!(
            "gateway {name} serves a socket file alone, and the Rust client dials TCP"
        )),
        _ => Err(format!(
            "gateway {name}: no port variables {key}ip and {key}port"
        )),
    }
}

/// Returns whether node NODE runs a gateway, as the port variables VARS say:
/// gateway 0 of a gateway node has a port, or a socket path.
fn gw_node_q(node: u32, vars: &HashMap<String, String>) -> bool {
    vars.contains_key(&format!("x2{node}0port")) || vars.contains_key(&format!("x2l{node}0path"))
}

/// Returns the addresses of the gateways that SPEC names, a -gw value: a
/// comma-separated list whose elements are policy words and gateways, a gateway
/// being a node index, a node and a gateway, or a host:port, and several joined
/// by | one element.  As in lib_x2cli, the gateways named are the set, in the
/// order given, and a list that names none stands for every gateway node of the
/// instance, in node order.  A policy word names no gateway; the Rust client
/// carries no policy yet, so it dials the set in order.  An empty SPEC reads as
/// DFLT.
pub fn resolve_gw(spec: &str, dflt: &str) -> Result<Vec<String>, String> {
    let spec = if spec.is_empty() { dflt } else { spec };
    let mut vars: Option<HashMap<String, String>> = None;
    let mut ret = Vec::new();
    for name in gw_terms(spec) {
        if short_q(name) {
            if vars.is_none() {
                vars = Some(port_vars());
            }
            ret.push(resolve_short(name, vars.as_ref().unwrap())?);
        } else {
            ret.push(name.to_string());
        }
    }
    if ret.is_empty() {
        let v = match vars {
            Some(v) => v,
            None => port_vars(),
        };
        let mut node = 0;
        while gw_node_q(node, &v) {
            ret.push(resolve_short(&node.to_string(), &v)?);
            node += 1;
        }
    }
    if ret.is_empty() {
        return Err(format!("-gw:{spec} names no gateway of the local instance"));
    }
    Ok(ret)
}

/// The credential the tool logs in with.
#[derive(Clone, Debug, Default, PartialEq)]
pub struct Cred {
    /// The bearer token; empty logs in with no credentials.
    pub token: String,
    /// The cluster a gateway must announce before the token goes to it, set
    /// when the token is a stored one.
    pub env: String,
    /// A principal was named but no cluster was, so no stored token goes out.
    pub noenv: bool,
}

/// Returns the credential that the tool logs in with, picked as lib_x2cli
/// picks it (SetCred, IntendedEnv, ResolveToken).  An explicit -token wins.
/// Otherwise -user, or -r for root, names a principal, and its token is the one
/// the local instance holds for it on the intended cluster (`intended_env`),
/// else the one that ~/.x2/token.ssim holds for it there, else the one credd
/// holds for it there (`credd_token`), else empty; a gateway must then
/// announce that cluster.  With no intended cluster, no
/// stored token goes out (noenv).  With no principal named, the token is
/// $X2TOKEN, or empty.
pub fn token(cmd: &Cmdline, dflt: &str) -> Result<Cred, String> {
    let mut user = cmd.str("user", "");
    if user.is_empty() && cmd.flag("r")? {
        user = "root".to_string();
    }
    let token = cmd.str("token", "");
    if !token.is_empty() {
        return Ok(Cred {
            token,
            ..Cred::default()
        });
    }
    if user.is_empty() {
        let token = std::env::var("X2TOKEN").unwrap_or_default();
        return Ok(Cred {
            token,
            ..Cred::default()
        });
    }
    let spec = cmd.str("gw", "");
    let spec = if spec.is_empty() {
        dflt.to_string()
    } else {
        spec
    };
    let env = intended_env(cmd, &spec);
    if env.is_empty() {
        return Ok(Cred {
            noenv: true,
            ..Cred::default()
        });
    }
    // an absent file holds no token
    let home = std::env::var("HOME")
        .ok()
        .and_then(|h| std::fs::read_to_string(std::path::Path::new(&h).join(".x2/token.ssim")).ok())
        .unwrap_or_default();
    let mut token = principal_token(&user, &env, &instance_vars(true), &home);
    if token.is_empty() {
        token = credd_token(&user, &env);
    }
    Ok(Cred {
        token,
        env,
        noenv: false,
    })
}

/// Returns the cluster the tool means to reach, named before any gateway
/// answers (lib_x2cli IntendedEnv): the tool's -env, else $X2ENV, else the
/// local instance's x2env when SPEC, a -gw value, names the instance's own
/// gateways (`instance_gw_q`).  A gateway named by its address belongs to no
/// known cluster, so the return is empty there.
fn intended_env(cmd: &Cmdline, spec: &str) -> String {
    let mut ret = cmd.str("env", "");
    if ret.is_empty() {
        ret = std::env::var("X2ENV").unwrap_or_default();
    }
    if ret.is_empty() {
        let mut vars = instance_vars(false);
        if instance_gw_q(spec, &vars) {
            ret = vars.remove("x2env").unwrap_or_default();
        }
    }
    ret
}

/// Returns the gateway terms SPEC, a -gw value, names, as lib_x2cli
/// InstallGwList reads it: comma-separated elements, each read trimmed; an
/// empty element names nothing, an element that is a policy word (random,
/// first, lb, home) sets the policy and names no gateway, and any other element
/// names the terms it joins with |, each read trimmed.  A policy word joined
/// with | to another term is a term itself, an address.  The dial list
/// (`resolve_gw`) and the token gate (`instance_gw_q`) both read SPEC here, so
/// the gateways the token may go to are the ones the tool dials.
fn gw_terms(spec: &str) -> Vec<&str> {
    spec.split(',')
        .map(str::trim)
        .filter(|e| !e.is_empty() && !matches!(*e, "random" | "first" | "lb" | "home"))
        .flat_map(|e| e.split('|'))
        .map(str::trim)
        .filter(|n| !n.is_empty())
        .collect()
}

/// Returns whether every gateway that SPEC, a -gw value, names (`gw_terms`) is
/// one of the local instance's, whose variables are VARS: a node index, a node
/// and a gateway, or an address the instance's port variables name
/// (`instance_addr_q`).
fn instance_gw_q(spec: &str, vars: &HashMap<String, String>) -> bool {
    gw_terms(spec)
        .into_iter()
        .all(|n| short_q(n) || instance_addr_q(n, vars))
}

/// Returns whether HOST, the host of a dialed address, names the loopback:
/// empty, 127.0.0.1 or localhost.
fn loopback_q(host: &str) -> bool {
    matches!(host, "" | "127.0.0.1" | "localhost")
}

/// Returns whether TERM, a gateway named by address or socket path, is a
/// gateway of the instance whose variables are VARS (lib_x2cli InstanceGwQ):
/// a socket path an `x2<n><p>path` variable holds, or the host:port of one
/// gateway, both read from that gateway's variables: its `x2<s><n><p>port`
/// variable holds the port, and the host is the value of one of its ip
/// variables (`x2<s><n><p>ip`, `x2<s><n><p>ip_<plane>`), or the loopback when
/// one of them is empty or the loopback or the gateway has none (lib_x2cli
/// GwVarAddrQ).
fn instance_addr_q(term: &str, vars: &HashMap<String, String>) -> bool {
    let (host, port) = term.rsplit_once(':').unwrap_or((term, ""));
    let addr_q = |key: &str| {
        let plane = format!("{key}ip_");
        let ips: Vec<&String> = vars
            .iter()
            .filter(|(k, _)| *k == &format!("{key}ip") || k.starts_with(&plane))
            .map(|(_, v)| v)
            .collect();
        ips.iter()
            .any(|v| v.as_str() == host || (loopback_q(host) && loopback_q(v)))
            || (ips.is_empty() && loopback_q(host))
    };
    vars.iter()
        .filter(|(k, _)| k.starts_with("x2"))
        .any(|(k, v)| {
            (k.ends_with("path") && v == term)
                || (k.ends_with("port") && v == port && addr_q(&k[..k.len() - 4]))
        })
}

/// Returns the token of principal USER on the cluster ENV: the token that the
/// local instance's variables VARS hold for it (`x2token_<user>`) when the
/// instance's cluster (x2env) is ENV, else the token of the x2db.token row of
/// HOME, the text of the user's token file, for USER on ENV, else empty
/// (lib_x2cli ResolveToken).  A host that deployed several clusters holds the
/// instance tokens of the last one alone.
fn principal_token(user: &str, env: &str, vars: &HashMap<String, String>, home: &str) -> String {
    let inst_env = vars.get("x2env").map(String::as_str).unwrap_or("");
    match vars.get(&format!("x2token_{user}")) {
        Some(t) if !env.is_empty() && inst_env == env && !t.is_empty() => return t.clone(),
        _ => {}
    }
    let mut ret = String::new();
    for line in home.lines() {
        let tup = Tuple::read(line);
        if tup.head == "x2db.token" && tup.get("user") == user && tup.get("env") == env {
            ret = tup.get("token").to_string();
        }
    }
    ret
}

/// Returns the name under which credd holds the token of principal USER on
/// the cluster ENV: `x2.<env>.<user>` (lib_x2cli GetCredName).
fn cred_name(user: &str, env: &str) -> String {
    format!("x2.{env}.{user}")
}

/// Returns the token credd holds for principal USER on the cluster ENV
/// (`cred_name`), or empty when ENV is empty, no daemon answers on
/// $HOME/.ssh/credd/credd.sock, or it refuses or holds no such name (lib_x2cli
/// TokenFromCredd).  The request is one lib_cred.ShowReq tuple on one line; the
/// reply is one lib_cred.Value or lib_cred.Error tuple on one line, read within
/// two seconds (lib_cred Request).
fn credd_token(user: &str, env: &str) -> String {
    if env.is_empty() {
        return String::new();
    }
    let home = std::env::var("HOME").unwrap_or_default();
    let path = format!("{home}/.ssh/credd/credd.sock");
    let req = format!(
        "lib_cred.ShowReq{}{}\n",
        keyval("client", "x2tool"),
        keyval("name", &cred_name(user, env))
    );
    let mut line = String::new();
    let ok = UnixStream::connect(&path)
        .and_then(|mut sock| {
            sock.set_read_timeout(Some(Duration::from_secs(2)))?;
            sock.set_write_timeout(Some(Duration::from_secs(2)))?;
            sock.write_all(req.as_bytes())?;
            io::BufReader::new(sock).read_line(&mut line)
        })
        .is_ok();
    let tup = Tuple::read(line.trim());
    if ok && tup.head == "lib_cred.Value" {
        tup.get("value").to_string()
    } else {
        String::new()
    }
}

/// Prints the line that lib_x2cli prints for the C++ tool TOOL when the
/// gateway closes the write role of stream SID for REASON, on stdout:
/// `<tool>.stream_closed`.
pub fn print_stream_closed(tool: &str, sid: StreamId, reason: Closereason) {
    println!(
        "{tool}.stream_closed  stream_id:{}  reason:{}",
        stream_id_string(sid),
        ssim_val(&reason.print())
    );
}

/// Prints the line that the C++ tool TOOL prints for an error the gateway sent,
/// for REASON with TEXT, on stderr: `<tool>.gw_error`.
pub fn print_gw_error(tool: &str, reason: Reason, text: &[u8]) {
    eprintln!(
        "{tool}.gw_error  reason:{}  text:{}",
        ssim_val(&reason.print()),
        ssim_val(&String::from_utf8_lossy(text))
    );
}

/// Prints the line that the C++ tool TOOL prints for a record of stream SID at
/// SEQ that the gateway rejected for REASON, on stderr: `<tool>.reject`.
pub fn print_reject(tool: &str, sid: StreamId, seq: u64, reason: Reason) {
    eprintln!(
        "{tool}.reject  stream_id:{}  seq:{seq}  reason:{}  comment:{}",
        stream_id_string(sid),
        ssim_val(&reason.print()),
        ssim_val("publish rejected; not recoverable")
    );
}

/// Returns ID in the Dewey form part[.stream[.lane]] that the C++ code prints
/// (lib_prot x2::StreamId_Print): an absent axis prints as x, and absent
/// trailing axes are left out, so a null id prints as x.
pub fn stream_id_string(id: StreamId) -> String {
    let none = StreamId::default();
    let mut ret = if id.part() != none.part() {
        id.part().to_string()
    } else {
        "x".to_string()
    };
    if id.stream() != none.stream() {
        ret += &format!(".{}", id.stream());
    } else if id.lane() != none.lane() {
        ret += ".x";
    }
    if id.lane() != none.lane() {
        ret += &format!(".{}", id.lane());
    }
    ret
}

/// Returns the error text of a request VERB that the x2cli library refused
/// with R, the refusal's why by name.
pub fn refusal_text(verb: &str, r: Refusal) -> String {
    format!(
        "x2: refused: the x2cli library refused the {verb}, why {}",
        Refusal::why_print(r.why)
    )
}

/// What a tool prints about its connections, on stderr and under the tool's
/// name, as lib_x2cli prints them of a C++ tool's connection:
///
/// ```text
/// <tool>.connected  gw:<gw>  path:<path>                a login after the first one
/// <tool>.disconnected  gw:<gw>  err:<err>               a connection ended, other than by the tool's leave
/// <tool>.connect_error  gw:<gw>  path:<path>  err:<err>  the run ended after its last dial failed
/// ```
///
/// gw is the gateway's host:port, and err the socket's error, empty when the
/// gateway closed the connection or the client hung it up.  The Rust tool
/// dials TCP alone, so path is empty.  -q silences the first two lines.  A
/// native-api userproc's connection runs over its shm pair, and prints none.
pub struct ConnLog {
    /// The name the lines carry: x2read, x2write.
    tool: &'static str,
    /// -q.
    quiet: bool,
    /// The connection runs over a shm pair.
    shm: bool,
    /// The logins so far.
    nlogin: u64,
    /// The connections lost other than by the tool's leave.
    ndrop: u64,
    /// The tool leaves.
    leaving: bool,
}

impl ConnLog {
    /// Returns the log of the tool TOOL that runs with the options OPTS, quiet
    /// when QUIET (-q).
    pub fn new(tool: &'static str, quiet: bool, opts: &x2::Options) -> ConnLog {
        ConnLog {
            tool,
            quiet,
            shm: opts.proc.is_some(),
            nlogin: 0,
            ndrop: 0,
            leaving: false,
        }
    }

    /// Prints the line of the event EV on stderr, when it has one.
    pub fn event(&mut self, ev: &Event<'_>) {
        if let Some(line) = self.line(ev) {
            eprintln!("{line}");
        }
    }

    /// Returns the line of the event EV, when it has one: a login after the
    /// first says connected, and a lost connection says disconnected, unless
    /// the tool leaves.
    fn line(&mut self, ev: &Event<'_>) -> Option<String> {
        let quiet = self.quiet || self.shm;
        match ev {
            Event::AuthOk { addr, .. } => {
                self.nlogin += 1;
                (self.nlogin > 1 && !quiet).then(|| {
                    let (gw, path) = (keyval("gw", addr), keyval("path", ""));
                    format!("{}.connected{gw}{path}", self.tool)
                })
            }
            Event::Disconnected { addr, error, .. } if !self.leaving => {
                self.ndrop += 1;
                (!quiet).then(|| {
                    let (gw, err) = (keyval("gw", addr), keyval("err", error));
                    format!("{}.disconnected{gw}{err}", self.tool)
                })
            }
            _ => None,
        }
    }

    /// Returns the logins so far, which the report of x2read prints as
    /// n_connect.
    pub fn nlogin(&self) -> u64 {
        self.nlogin
    }

    /// Returns the connections lost other than by the tool's leave, which the
    /// report of x2read prints as n_disconnect.
    pub fn ndrop(&self) -> u64 {
        self.ndrop
    }

    /// Marks the tool's own leave, after which a connection that ends prints
    /// no disconnected line.
    pub fn leave(&mut self) {
        self.leaving = true;
    }

    /// Takes RET, what the run returned, and prints its line on stderr, when
    /// it has one.  Returns whether these lines report the end, as lib_x2cli
    /// reports a run that ran out of dials: connect_error after a failed dial,
    /// and the disconnected line before it after a lost connection.  The tool
    /// then prints no error of its own.
    pub fn end(&self, ret: &Result<(), x2::Error>) -> bool {
        if let Some(line) = self.end_line(ret) {
            eprintln!("{line}");
        }
        let unreachable = Reason::Gateway_unreachable;
        !self.shm && matches!(ret, Err(x2::Error::Ended { reason, .. }) if *reason == unreachable)
    }

    /// Returns the line of RET, what the run returned: a run that ended at a
    /// gateway announcing another cluster says cluster_mismatch, and a run that
    /// ended after its last dial failed says connect_error with that dial's gateway and
    /// error, whatever -q says.
    fn end_line(&self, ret: &Result<(), x2::Error>) -> Option<String> {
        match ret {
            Err(x2::Error::Ended {
                mismatch: Some((intended, announced)),
                ..
            }) => {
                // lib_x2cli In_GUConnectMsg prints this line before it ends for Unauthorized
                let comment =
                    "the gateway answers for another cluster, so the stored token stays here";
                let (i, a, c) = (
                    keyval("intended", intended),
                    keyval("announced", announced),
                    keyval("comment", comment),
                );
                Some(format!("{}.cluster_mismatch{i}{a}{c}", self.tool))
            }
            Err(x2::Error::Ended {
                gw: Some(gw), text, ..
            }) if !self.shm => {
                let (gw, path, err) = (keyval("gw", gw), keyval("path", ""), keyval("err", text));
                Some(format!("{}.connect_error{gw}{path}{err}", self.tool))
            }
            _ => None,
        }
    }
}

/// Returns the options that the tool runs the loop with: the gateways that
/// CMD's -gw names, or that DFLT names when CMD has no -gw, and heartbeats, as
/// the C++ tools ask for.  It takes -token, -user and -r from CMD, and the dial
/// options of lib_x2cli: -conn_max_retry, passes over the gateways per outage
/// (6), -conn_backoff, the least seconds between two dials of one gateway (10),
/// and -conn_timeout, the seconds a dial has to connect (10), 0 waiting as long
/// as the system does.  The dials before the login spend the retry budget, as
/// lib_x2cli's do.  A principal's stored token goes with the cluster a gateway
/// must announce to get it, and a principal with no cluster prints TOOL's
/// no_env line.  A native-api userproc, which x2sup started with `-proc:`,
/// connects over its shm pair.
pub fn options(cmd: &Cmdline, tool: &str, dflt: &str) -> Result<x2::Options, String> {
    let retry = cmd.int("conn_max_retry", 6)?;
    let cred = token(cmd, dflt)?;
    if cred.noenv {
        let user = Some(cmd.str("user", ""))
            .filter(|u| !u.is_empty())
            .unwrap_or_else(|| "root".to_string());
        let comment = "an address -gw names no cluster, so no stored token is sent; pass -env:<cluster> or set X2ENV";
        eprintln!(
            "{tool}.no_env{}{}",
            keyval("user", &user),
            keyval("comment", comment)
        );
    }
    let mut ret = x2::Options {
        token: Some(cred.token).filter(|t| !t.is_empty()),
        env: cred.env,
        hb: true,
        proc: x2::proc_arg(),
        conn_max_retry: u32::try_from(retry).map_err(|_| format!("-conn_max_retry:{retry}"))?,
        conn_backoff: cmd.secs("conn_backoff", 10.0)?,
        conn_timeout: Some(cmd.secs("conn_timeout", 10.0)?).filter(|d| !d.is_zero()),
        ..Default::default()
    };
    if ret.proc.is_none() {
        ret.gw = resolve_gw(&cmd.str("gw", ""), dflt)?;
    }
    Ok(ret)
}

/// Returns ID as the C++ code prints an ams.ProcId: its process type by name,
/// its node index and its process index, joined by dashes.
pub fn proc_id_text(id: ProcId) -> String {
    let proctype = Proctype {
        value: id.proctype(),
    }
    .print();
    format!("{proctype}-{}-{}", id.nodeidx(), id.procidx())
}

unsafe extern "C" {
    fn geteuid() -> u32;
    #[cfg(target_os = "linux")]
    fn getxattr(
        path: *const std::ffi::c_char,
        name: *const std::ffi::c_char,
        value: *mut std::ffi::c_void,
        size: usize,
    ) -> isize;
    #[cfg(target_os = "macos")]
    fn acl_get_file(path: *const std::ffi::c_char, ty: c_int) -> *mut std::ffi::c_void;
    #[cfg(target_os = "macos")]
    fn acl_get_entry(
        acl: *mut std::ffi::c_void,
        entry_id: c_int,
        entry: *mut *mut std::ffi::c_void,
    ) -> c_int;
    #[cfg(target_os = "macos")]
    fn acl_free(obj: *mut std::ffi::c_void) -> c_int;
    #[cfg(target_os = "macos")]
    fn acl_get_tag_type(entry: *mut std::ffi::c_void, tag: *mut c_int) -> c_int;
    #[cfg(target_os = "macos")]
    fn acl_get_permset(entry: *mut std::ffi::c_void, perms: *mut *mut std::ffi::c_void) -> c_int;
    #[cfg(target_os = "macos")]
    fn acl_get_perm_np(perms: *mut std::ffi::c_void, perm: c_int) -> c_int;
}

/// acl_type_t ACL_TYPE_EXTENDED, acl_entry_id_t ACL_FIRST_ENTRY and
/// ACL_NEXT_ENTRY, acl_tag_t ACL_EXTENDED_DENY, and the acl_perm_t rights that
/// let an account write a path (ACL_WRITE_DATA, ACL_DELETE, ACL_APPEND_DATA,
/// ACL_DELETE_CHILD, ACL_WRITE_SECURITY, ACL_CHANGE_OWNER) of macOS sys/acl.h.
#[cfg(target_os = "macos")]
const ACL_TYPE_EXTENDED: c_int = 0x0000_0100;
#[cfg(target_os = "macos")]
const ACL_FIRST_ENTRY: c_int = 0;
#[cfg(target_os = "macos")]
const ACL_NEXT_ENTRY: c_int = -1;
#[cfg(target_os = "macos")]
const ACL_EXTENDED_DENY: c_int = 2;
#[cfg(target_os = "macos")]
const ACL_WRITE_RIGHTS: [c_int; 6] = [1 << 2, 1 << 4, 1 << 5, 1 << 6, 1 << 12, 1 << 13];

/// Returns the input that calls STOP at SIGTERM or SIGUSR1, as a C++ tool's
/// signal handler asks its main loop to end.  The tool watches the signals for
/// the life of its process.  x2sup stops a userproc with SIGTERM.
pub fn stop_on_signal<A: 'static>(stop: fn(&mut A, &mut Client)) -> io::Result<Input<A>> {
    let (input, feed) = Input::queue(move |a: &mut A, c: &mut Client, ()| stop(a, c), |_, _| {});
    let watch = x2::signal::watch(&[x2::signal::SIGTERM, x2::signal::SIGUSR1], move || {
        let _ = feed.send(());
    })?;
    std::mem::forget(watch);
    Ok(input)
}

#[cfg(test)]
mod tests {
    use super::*;

    /// Judge the private group on a host whose directory service lists no
    /// account, as sssd and winbind do by default:
    /// 1. Write a getent that answers the user's uid and gid by number, lists no
    ///    account and no group without a key, and counts its runs in a file.
    /// 2. Check that the user's primary group passes as its private group: the
    ///    user and the group are looked up by number (`account_entry`).
    /// 3. Check that a gid the lookup does not answer is no private group.
    /// 4. Judge the first gid again, and check that getent ran once per
    ///    question: the answers are kept for the process (`getent_rows`).
    #[test]
    fn private_group_looks_up_by_number() {
        use std::os::unix::fs::PermissionsExt;
        let dir = std::env::temp_dir().join(format!("rsx2tool-getent-{}", std::process::id()));
        std::fs::create_dir_all(&dir).unwrap();
        let euid = geteuid_now();
        let gid = 4242u32;
        let runs = dir.join("runs");
        let script = format!(
            "#!/bin/sh\necho run >> {runs}\n\
             [ \"$1 $2\" = \"passwd {euid}\" ] && echo 'me:x:{euid}:{gid}::/:/bin/sh'\n\
             [ \"$1 $2\" = \"group {gid}\" ] && echo 'me:x:{gid}:'\n\
             exit 0\n",
            runs = runs.display()
        );
        let prog = dir.join("getent");
        std::fs::write(&prog, script).unwrap();
        std::fs::set_permissions(&prog, std::fs::Permissions::from_mode(0o755)).unwrap();
        let prog = prog.to_str().unwrap();
        assert!(
            private_group_with_q(prog, gid),
            "the user and group found by number"
        );
        assert!(
            !private_group_with_q(prog, gid + 1),
            "a gid no lookup answers"
        );
        let before = std::fs::read_to_string(&runs).unwrap().lines().count();
        assert!(private_group_with_q(prog, gid));
        let after = std::fs::read_to_string(&runs).unwrap().lines().count();
        assert_eq!(before, after, "getent ran again for a question it answered");
        std::fs::remove_dir_all(&dir).unwrap();
    }

    /// Read an instance's files without x2cfg, and check what the tool takes from
    /// them:
    /// 1. Write an instance with x2env env1, x2 gateway 0-1 and a token for alice.
    /// 2. Check that the port vars hold x2env, the gateway's port and initdir.
    /// 3. Check that the token vars hold alice's token, and that -gw:0-1 resolves.
    /// 4. Read a directory with no instance, and then one whose var.ssim is a
    ///    directory, and check that each reads no var.
    #[test]
    fn instance_vars_read_the_instance_files() {
        let dir = std::env::temp_dir().join(format!("rsx2tool-inst-{}", std::process::id()));
        let dir = dir.to_str().unwrap().to_string();
        std::fs::create_dir_all(format!("{dir}/data/atfdb")).unwrap();
        std::fs::write(
            format!("{dir}/data/atfdb/var.ssim"),
            "atfdb.var  var:x2env  value:env1\natfdb.var  var:x201ip  value:''\natfdb.var  var:x201port  value:10002\n",
        )
        .unwrap();
        std::fs::write(
            format!("{dir}/data/atfdb/token.ssim"),
            "x2db.token  user:alice  token:t0ken\n",
        )
        .unwrap();
        let vars = instance_vars_in(&dir, false);
        assert_eq!(vars["x2env"], "env1");
        assert_eq!(vars["x201port"], "10002");
        assert_eq!(vars["initdir"], dir);
        assert!(!vars.contains_key("x2token_alice"));
        let vars = instance_vars_in(&dir, true);
        assert_eq!(vars["x2token_alice"], "t0ken");
        assert_eq!(resolve_short("0-1", &vars).unwrap(), "0.0.0.0:10002");
        assert!(instance_vars_in(&format!("{dir}/none"), true).is_empty());
        // a var.ssim that can not be read, here a directory, reads as no file
        std::fs::create_dir_all(format!("{dir}/unreadable/data/atfdb/var.ssim")).unwrap();
        assert!(instance_vars_in(&format!("{dir}/unreadable"), true).is_empty());
        std::fs::remove_dir_all(&dir).unwrap();
    }

    /// Parse a command line as atf_x2 writes one, and check the options, the
    /// list option, the positional arguments, the diagnostic options and the
    /// refusal of an option the tool did not name.
    #[test]
    fn parse_takes_the_amc_command_line() {
        let args = [
            "-gw:0",
            "-stream:/a",
            "-stream:/b",
            "-q:Y",
            "-report",
            "-trace:slowness",
            "-v",
            "-d",
            "/c",
        ];
        let c = parse(
            args.iter().map(|a| a.to_string()),
            &["gw", "stream", "q", "report"],
        )
        .unwrap();
        assert_eq!(c.str("gw", "random"), "0");
        assert_eq!(c.str("format", "human"), "human");
        assert_eq!(c.list("stream"), vec!["/a", "/b"]);
        assert_eq!(c.flag("q"), Ok(true));
        assert_eq!(c.flag("report"), Ok(true));
        assert_eq!(c.pos, vec!["/c"]);
        assert!(parse(["-bogus:1".to_string()].into_iter(), &["gw"]).is_err());
    }

    /// Print stream ids with each axis present or absent, and check the Dewey
    /// form the C++ code prints, and quote ssim values as the C++ tools do.
    #[test]
    fn stream_id_and_values_print_as_cpp() {
        let id = |part: u64, stream: u64, lane: u64| StreamId {
            value: part << 52 | stream << 10 | lane,
        };
        let (p, s, l) = ((1 << 12) - 1, (1 << 42) - 1, (1 << 10) - 1);
        assert_eq!(stream_id_string(id(p, s, l)), "x");
        assert_eq!(stream_id_string(id(1, 9, 0)), "1.9.0");
        assert_eq!(stream_id_string(id(2, s, 3)), "2.x.3");
        assert_eq!(stream_id_string(id(p, 7, l)), "x.7");
        assert_eq!(stream_id_string(id(4, s, l)), "4");
    }

    /// Resolve a list that names gateways beside a policy word, and check that
    /// the word names none and that | joins gateways into one element.
    #[test]
    fn resolve_gw_takes_the_named_set() {
        assert_eq!(
            resolve_gw("home,127.0.0.1:2|127.0.0.1:3,127.0.0.1:1", "random"),
            Ok(vec![
                "127.0.0.1:2".to_string(),
                "127.0.0.1:3".to_string(),
                "127.0.0.1:1".to_string()
            ])
        );
    }

    /// Pick a principal's token from the instance's variables and from a token
    /// file, and check that the instance's token wins on its own cluster, that
    /// the file's row must name the principal and the cluster, and that an
    /// unnamed instance gives no token of its own.
    #[test]
    fn principal_token_takes_instance_then_home() {
        let home = "x2db.token  token:fromhome  user:root  hash:\"\"  env:dev1\n\
                    x2db.token  token:other  user:root  hash:\"\"  env:prod\n\
                    x2db.token  token:\"a b\"  user:bob  env:dev1\n";
        let mut vars: HashMap<String, String> = [("x2env", "dev1"), ("x2token_root", "frominst")]
            .iter()
            .map(|(k, v)| (k.to_string(), v.to_string()))
            .collect();
        assert_eq!(principal_token("root", "dev1", &vars, home), "frominst");
        assert_eq!(principal_token("root", "prod", &vars, home), "other");
        assert_eq!(principal_token("bob", "dev1", &vars, home), "a b");
        assert_eq!(principal_token("carol", "dev1", &vars, home), "");
        vars.remove("x2env");
        assert_eq!(principal_token("root", "", &vars, home), "");
    }

    /// Pick the token of a command line that names a token outright, and check
    /// that -token wins.  The address-named gateway is a step of
    /// `token_follows_the_intended_env`, which sets the variables it reads.
    #[test]
    fn token_follows_lib_x2cli() {
        let known = ["gw", "token", "user", "r"];
        let run = |args: &[&str]| {
            token(
                &parse(args.iter().map(|a| a.to_string()), &known).unwrap(),
                "random",
            )
        };
        assert_eq!(run(&["-token:outright", "-r"]).unwrap().token, "outright");
        let vars: HashMap<String, String> = [
            ("x200port", "10002"),
            ("x200ip", ""),
            ("x201port", "10012"),
            ("x201ip", "10.0.0.5"),
            ("x2l00path", "/run/x2/gw.sock"),
        ]
        .iter()
        .map(|(k, v)| (k.to_string(), v.to_string()))
        .collect();
        assert!(
            instance_gw_q("random", &vars)
                && instance_gw_q("0,1-2", &vars)
                && !instance_gw_q("0,h:1", &vars)
        );
        // a policy word joined by | is an address, which keeps the stored token home, and the
        // dial list reads each element and term trimmed, as the gate does (gw_terms)
        assert!(!instance_gw_q("random|0", &vars) && instance_gw_q(" 0 , 1 ", &vars));
        assert_eq!(
            resolve_gw("random|127.0.0.1:2, 127.0.0.1:3 ", "random"),
            Ok(vec![
                "random".to_string(),
                "127.0.0.1:2".to_string(),
                "127.0.0.1:3".to_string()
            ])
        );
        // an address the port vars name is the instance's, as in C++
        assert!(
            instance_gw_q(":10002", &vars)
                && instance_gw_q("127.0.0.1:10002|localhost:10002", &vars)
        );
        assert!(instance_gw_q("10.0.0.5:10012", &vars) && instance_gw_q("/run/x2/gw.sock", &vars));
        assert!(
            !instance_gw_q("203.0.113.5:10002", &vars) && !instance_gw_q("127.0.0.1:10003", &vars)
        );
        // the loopback at a remote gateway's port, and one gateway's host with another's port,
        // reach no gateway of the instance
        assert!(!instance_gw_q("localhost:10012", &vars) && !instance_gw_q(":10012", &vars));
        assert!(!instance_gw_q("10.0.0.5:10002", &vars));
        // an empty element names nothing, and an element is read trimmed
        assert!(instance_gw_q("0,", &vars) && instance_gw_q("0, 1", &vars));
    }

    /// Parse command lines with and without the dial options, and check that
    /// -conn_max_retry, -conn_backoff and -conn_timeout reach the options with
    /// lib_x2cli's defaults, 6, 10 s and 10 s, that a backoff of 0 dials at
    /// once, that a timeout of 0 leaves the dial to the system, and that a
    /// negative backoff or timeout is refused.
    #[test]
    fn options_take_the_retry_budget_and_backoff() {
        let known = ["gw", "conn_max_retry", "conn_backoff", "conn_timeout"];
        let run = |args: &[&str]| {
            options(
                &parse(args.iter().map(|a| a.to_string()), &known).unwrap(),
                "x2read",
                "random",
            )
        };
        let o = run(&["-gw:127.0.0.1:1"]).unwrap();
        assert_eq!(o.conn_max_retry, 6);
        assert_eq!(o.conn_backoff, Duration::from_secs(10));
        assert_eq!(o.conn_timeout, Some(Duration::from_secs(10)));
        let o = run(&[
            "-gw:127.0.0.1:1",
            "-conn_max_retry:0",
            "-conn_backoff:0.25",
            "-conn_timeout:2.5",
        ])
        .unwrap();
        assert_eq!(o.conn_max_retry, 0);
        assert_eq!(o.conn_backoff, Duration::from_millis(250));
        assert_eq!(o.conn_timeout, Some(Duration::from_millis(2500)));
        assert_eq!(o.gw, vec!["127.0.0.1:1".to_string()]);
        let o = run(&["-gw:127.0.0.1:1", "-conn_backoff:0", "-conn_timeout:0"]).unwrap();
        assert_eq!(o.conn_backoff, Duration::ZERO);
        assert_eq!(o.conn_timeout, None);
        assert!(run(&["-gw:127.0.0.1:1", "-conn_backoff:-1"]).is_err());
        assert!(run(&["-gw:127.0.0.1:1", "-conn_timeout:-1"]).is_err());
        assert!(run(&["-gw:127.0.0.1:1", "-conn_timeout:never"]).is_err());
        assert!(run(&["-gw:127.0.0.1:1", "-conn_backoff:soon"]).is_err());
        assert!(run(&["-gw:127.0.0.1:1", "-conn_max_retry:-1"]).is_err());
    }

    /// Feed a log two logins and a loss, then the tool's leave and a loss,
    /// then a run that ended after a failed dial, and check the lines that
    /// lib_x2cli prints, and that -q keeps the connect_error line alone:
    /// 1. Check that the first login prints nothing, and that a loss and the
    ///    next login print disconnected and connected.
    /// 2. Leave, and check that a loss prints nothing, and that the log
    ///    counted two logins and the one loss before the leave.
    /// 3. Check that the end after a failed dial prints connect_error.
    /// 4. Repeat with -q, and check that only connect_error prints.
    #[test]
    fn conn_log_prints_the_lib_x2cli_lines() {
        let opts = x2::Options::new("h:1");
        let auth = Event::AuthOk {
            msg: Default::default(),
            addr: "h:1",
        };
        let lost = Event::Disconnected {
            msg: Default::default(),
            addr: "h:1",
            error: "Connection reset by peer",
        };
        let end = Err(x2::Error::Ended {
            reason: Reason::Gateway_unreachable,
            text: "Connection refused".into(),
            gw: Some("h:1".into()),
            mismatch: None,
        });
        let mut log = ConnLog::new("x2read", false, &opts);
        assert_eq!(log.line(&auth), None);
        assert_eq!(
            log.line(&lost).as_deref(),
            Some("x2read.disconnected  gw:h:1  err:\"Connection reset by peer\"")
        );
        assert_eq!(
            log.line(&auth).as_deref(),
            Some("x2read.connected  gw:h:1  path:\"\"")
        );
        log.leave();
        assert_eq!(log.line(&lost), None);
        assert_eq!((log.nlogin(), log.ndrop()), (2, 1));
        let connect_error = "x2read.connect_error  gw:h:1  path:\"\"  err:\"Connection refused\"";
        assert_eq!(log.end_line(&end).as_deref(), Some(connect_error));
        assert_eq!(log.end_line(&Ok(())), None);
        let mut quiet = ConnLog::new("x2read", true, &opts);
        assert_eq!((quiet.line(&auth), quiet.line(&lost)), (None, None));
        assert_eq!(quiet.line(&auth), None);
        assert_eq!(quiet.end_line(&end).as_deref(), Some(connect_error));
    }

    /// Resolve gateway names against port variables, and check that a node
    /// index takes the host:port whenever x2cfg prints its ip, an empty one
    /// standing for this host, and that a gateway on a socket file alone is
    /// refused.
    #[test]
    fn resolve_short_counts_printed_variables() {
        let vars: HashMap<String, String> = [
            ("x200ip", "10.0.0.1"),
            ("x200port", "8850"),
            ("x2l10path", "temp/x.sock"),
            ("x220ip", ""),
            ("x220port", "13001"),
        ]
        .iter()
        .map(|(k, v)| (k.to_string(), v.to_string()))
        .collect();
        assert_eq!(resolve_short("0", &vars), Ok("10.0.0.1:8850".to_string()));
        assert_eq!(resolve_short("2", &vars), Ok("0.0.0.0:13001".to_string()));
        // the ext plane's address comes first, as lib_x2cli's for the C++ tools
        let plane: HashMap<String, String> = [
            ("x240ip", "10.0.0.4"),
            ("x240netextip", "192.0.2.4"),
            ("x240port", "8854"),
        ]
        .iter()
        .map(|(k, v)| (k.to_string(), v.to_string()))
        .collect();
        assert_eq!(resolve_short("4", &plane), Ok("192.0.2.4:8854".to_string()));
        assert!(resolve_short("1", &vars).is_err());
        assert!(
            gw_node_q(0, &vars)
                && gw_node_q(1, &vars)
                && gw_node_q(2, &vars)
                && !gw_node_q(3, &vars)
        );
    }

    /// Print proc ids, and check each against what the C++ code prints: a proc
    /// id with a named process type and with type 0.
    #[test]
    fn values_print_as_cpp() {
        let mut id = ProcId::default();
        id.set_proctype(Proctype::x2read.value);
        id.set_nodeidx(2);
        id.set_procidx(3);
        assert_eq!(proc_id_text(id), "x2read-2-3");
        assert_eq!(proc_id_text(ProcId::default()), "-0-0");
    }

    /// Judge the errors an ACL probe may fail with, and check that only an
    /// absent or unsupported attribute reads as no ACL (lib_x2cli
    /// AclAbsentErrQ), so the instance judge fails closed:
    /// 1. Check that ENOENT and ENOTSUP read as no ACL.
    /// 2. Check that EACCES (13) and EIO (5) do not.
    #[test]
    fn acl_absent_err_fails_closed() {
        assert!(acl_absent_err(ENOENT));
        #[cfg(any(target_os = "linux", target_os = "macos"))]
        assert!(acl_absent_err(ENOTSUP));
        assert!(!acl_absent_err(13));
        assert!(!acl_absent_err(5));
    }

    /// Judge instance directories that other accounts may or may not write, as
    /// lib_x2cli's GetInitdir judges them (InstanceRefusedPath):
    /// 1. Make an instance below a fresh directory and check that it passes.
    /// 2. Check that the instance directory o+w is refused, as itself.
    /// 3. Check that its parent o+w is refused, as the parent.
    /// 4. Check that a sticky parent o+w passes above an entry the user owns.
    /// 5. Check that a var.ssim o+w is refused, as the file.
    /// 6. Link an own directory's entry data to a data directory under a
    ///    world-writable parent, and check that the parent is refused.  Link
    ///    another own directory's data to the link cur in that parent, cur
    ///    leading to an own release, and check that the parent is refused: the
    ///    directory holding an intermediate link is judged.  Link a third
    ///    directory's data through the link named by the byte 0xff, which is
    ///    no UTF-8, to the data under the world-writable parent, and check
    ///    that the parent is refused: the walk follows a target as bytes.
    /// 7. Give an own directory at mode 0775 an access ACL that grants another
    ///    uid rwx (set as the binary xattr), and check that `path_refusal`
    ///    names the ACL; skip the step when the file system takes no ACL.
    /// 8. Check the private-group rule on its own.
    #[test]
    fn instance_refused_path_follows_lib_x2cli() {
        use std::os::unix::fs::PermissionsExt;
        let mode = |p: &str, m: u32| {
            std::fs::set_permissions(p, std::fs::Permissions::from_mode(m)).unwrap()
        };
        let base = std::fs::canonicalize(std::env::temp_dir())
            .unwrap()
            .join(format!("rsx2tool-own-{}", std::process::id()));
        let base = base.display().to_string();
        let inst = format!("{base}/inst");
        std::fs::create_dir_all(format!("{inst}/data/atfdb")).unwrap();
        let var = format!("{inst}/data/atfdb/var.ssim");
        std::fs::write(&var, "atfdb.var  var:x2env  value:env1\n").unwrap();
        mode(&base, 0o700);
        mode(&inst, 0o755);
        mode(&var, 0o644);
        assert_eq!(instance_refused_path(&inst), "");
        mode(&inst, 0o777);
        assert_eq!(instance_refused_path(&inst), inst);
        assert!(path_refusal(&inst).contains("chmod g-w,o-w"));
        mode(&inst, 0o755);
        mode(&base, 0o777);
        assert_eq!(instance_refused_path(&inst), base);
        mode(&base, 0o1777);
        assert_eq!(instance_refused_path(&inst), "");
        mode(&base, 0o700);
        mode(&var, 0o666);
        assert_eq!(instance_refused_path(&inst), var);
        mode(&var, 0o644);
        let open = format!("{base}/open");
        std::fs::create_dir_all(format!("{open}/inst2/data/atfdb")).unwrap();
        mode(&open, 0o777);
        let linked = format!("{base}/linked");
        std::fs::create_dir_all(&linked).unwrap();
        std::os::unix::fs::symlink(format!("{open}/inst2/data"), format!("{linked}/data")).unwrap();
        assert_eq!(instance_refused_path(&linked), open);
        let rel = format!("{base}/rel");
        std::fs::create_dir_all(format!("{rel}/data/atfdb")).unwrap();
        std::os::unix::fs::symlink(format!("{rel}/data"), format!("{open}/cur")).unwrap();
        let chained = format!("{base}/chained");
        std::fs::create_dir_all(&chained).unwrap();
        std::os::unix::fs::symlink(format!("{open}/cur"), format!("{chained}/data")).unwrap();
        assert_eq!(instance_refused_path(&chained), open);
        {
            use std::os::unix::ffi::OsStrExt;
            let raw = |p: &[u8]| std::path::PathBuf::from(std::ffi::OsStr::from_bytes(p));
            let ff = [base.as_bytes(), b"/\xff"].concat();
            // macOS's APFS refuses a name that is no UTF-8 (EILSEQ), so there
            // no link is named by the byte
            if std::os::unix::fs::symlink(format!("{open}/inst2"), raw(&ff)).is_ok() {
                let bytelinked = format!("{base}/bytelinked");
                std::fs::create_dir_all(&bytelinked).unwrap();
                std::os::unix::fs::symlink(
                    raw(&[ff.as_slice(), b"/data"].concat()),
                    format!("{bytelinked}/data"),
                )
                .unwrap();
                assert_eq!(instance_refused_path(&bytelinked), open);
            } else {
                eprintln!(
                    "skip the byte-named link: the filesystem refuses a name that is no UTF-8"
                );
            }
        }
        mode(&open, 0o755);
        let acl = format!("{base}/acl");
        std::fs::create_dir_all(&acl).unwrap();
        mode(&acl, 0o775);
        if set_acl(&acl, 65534) {
            assert!(
                path_refusal(&acl).contains("POSIX ACL"),
                "{}",
                path_refusal(&acl)
            );
        } else {
            eprintln!("skip the ACL step: setxattr failed");
        }
        std::fs::remove_dir_all(&base).unwrap();
        let me = ["me".to_string()];
        assert!(private_group_rule_q(5, "me", 5, "me", &me, &[7, 8]));
        assert!(!private_group_rule_q(
            5,
            "me",
            5,
            "me",
            &["me".to_string(), "you".to_string()],
            &[7]
        ));
        assert!(!private_group_rule_q(5, "me", 5, "me", &[], &[5]));
        assert!(!private_group_rule_q(5, "me", 6, "me", &[], &[]));
        assert!(!private_group_rule_q(5, "staff", 5, "me", &[], &[]));
    }

    /// Pick a principal's token by the cluster the operator means
    /// (`intended_env`), as lib_x2cli picks it:
    /// 1. Name an instance of cluster dev1 by X2INITDIR, holding root's token,
    ///    and a token file holding root's token on prod.
    /// 2. Check that a short -gw takes the instance's token, for dev1.
    /// 3. Check that X2ENV, and then -env, of prod take the token file's prod row.
    /// 4. Check that an address -gw, alone and listed with a node, names no
    ///    cluster, so no stored token goes out, and that X2ENV, and then -env,
    ///    of prod name one there.
    /// 5. Drop x2env from the instance, and check that a short -gw with no
    ///    X2ENV names no cluster either (noenv), though the token file holds a
    ///    row with an empty env.
    /// 6. Unset X2INITDIR, enter a directory whose temp is a link to a
    ///    directory under a world-writable parent, holding a pointer, and
    ///    check that `initdir` refuses: temp is judged where it leads.
    ///
    /// NOTE: the case sets process environment variables and the working
    /// directory, which no other case of this binary reads.
    #[test]
    fn token_follows_the_intended_env() {
        let dir = std::env::temp_dir().join(format!("rsx2tool-env-{}", std::process::id()));
        let dir = dir.display().to_string();
        std::fs::create_dir_all(format!("{dir}/inst/data/atfdb")).unwrap();
        std::fs::create_dir_all(format!("{dir}/home/.x2")).unwrap();
        let var = format!("{dir}/inst/data/atfdb/var.ssim");
        std::fs::write(&var, "atfdb.var  var:x2env  value:dev1\natfdb.var  var:x200ip  value:\"\"\natfdb.var  var:x200port  value:10002\n").unwrap();
        std::fs::write(
            format!("{dir}/inst/data/atfdb/token.ssim"),
            "x2db.token  user:root  token:frominst\n",
        )
        .unwrap();
        std::fs::write(
            format!("{dir}/home/.x2/token.ssim"),
            "x2db.token  user:root  token:homeprod  env:prod\nx2db.token  user:root  token:homenone  env:\"\"\n",
        )
        .unwrap();
        // SAFETY: no other thread of this test binary reads these variables
        unsafe {
            std::env::set_var("X2INITDIR", format!("{dir}/inst"));
            std::env::set_var("HOME", format!("{dir}/home"));
            std::env::remove_var("X2ENV");
        }
        let known = ["gw", "token", "user", "r", "env"];
        let run = |args: &[&str]| {
            token(
                &parse(args.iter().map(|a| a.to_string()), &known).unwrap(),
                "random",
            )
        };
        let cred = |token: &str, env: &str| Cred {
            token: token.into(),
            env: env.into(),
            noenv: false,
        };
        assert_eq!(run(&["-r", "-gw:0"]), Ok(cred("frominst", "dev1")));
        unsafe { std::env::set_var("X2ENV", "prod") };
        assert_eq!(run(&["-r", "-gw:0"]), Ok(cred("homeprod", "prod")));
        unsafe { std::env::remove_var("X2ENV") };
        assert_eq!(
            run(&["-r", "-gw:0", "-env:prod"]),
            Ok(cred("homeprod", "prod"))
        );
        let addr = parse(["-gw:203.0.113.5:10002".to_string()].into_iter(), &known).unwrap();
        assert_eq!(intended_env(&addr, "203.0.113.5:10002"), "");
        let own = parse(["-gw:127.0.0.1:10002".to_string()].into_iter(), &known).unwrap();
        assert_eq!(intended_env(&own, "127.0.0.1:10002"), "dev1");
        let noenv = Cred {
            noenv: true,
            ..Cred::default()
        };
        assert_eq!(run(&["-r", "-gw:203.0.113.5:10002"]), Ok(noenv.clone()));
        assert_eq!(run(&["-user:bob", "-gw:0,127.0.0.1:1"]), Ok(noenv.clone()));
        unsafe { std::env::set_var("X2ENV", "prod") };
        assert_eq!(
            run(&["-r", "-gw:203.0.113.5:10002"]),
            Ok(cred("homeprod", "prod"))
        );
        unsafe { std::env::remove_var("X2ENV") };
        assert_eq!(
            run(&["-r", "-gw:203.0.113.5:10002", "-env:prod"]),
            Ok(cred("homeprod", "prod"))
        );
        std::fs::write(
            &var,
            "atfdb.var  var:x200ip  value:\"\"\natfdb.var  var:x200port  value:10002\n",
        )
        .unwrap();
        assert_eq!(run(&["-r", "-gw:0"]), Ok(noenv));
        use std::os::unix::fs::PermissionsExt;
        let mode = |p: &str, m: u32| {
            std::fs::set_permissions(p, std::fs::Permissions::from_mode(m)).unwrap()
        };
        let real = std::fs::canonicalize(&dir).unwrap().display().to_string();
        mode(&real, 0o700);
        std::fs::create_dir_all(format!("{real}/tmpopen/temp")).unwrap();
        std::fs::write(
            format!("{real}/tmpopen/temp/x2dir"),
            format!("{real}/inst\n"),
        )
        .unwrap();
        mode(&format!("{real}/tmpopen"), 0o777);
        std::fs::create_dir_all(format!("{real}/tmplink")).unwrap();
        std::os::unix::fs::symlink(
            format!("{real}/tmpopen/temp"),
            format!("{real}/tmplink/temp"),
        )
        .unwrap();
        let cwd = std::env::current_dir().unwrap();
        unsafe { std::env::remove_var("X2INITDIR") };
        std::env::set_current_dir(format!("{real}/tmplink")).unwrap();
        let found = initdir();
        std::env::set_current_dir(cwd).unwrap();
        mode(&format!("{real}/tmpopen"), 0o755);
        assert_eq!(found, "");
        std::fs::remove_dir_all(&dir).unwrap();
    }

    /// Set on PATH the binary value of a POSIX access ACL that grants the
    /// owner, the uid UID, the owning group and the mask rwx, and others r-x:
    /// a header u32 2, then per entry a u16 tag, a u16 perm and a u32 id.
    /// Returns whether the file system took it.
    #[cfg(target_os = "linux")]
    fn set_acl(path: &str, uid: u32) -> bool {
        unsafe extern "C" {
            fn setxattr(
                path: *const std::ffi::c_char,
                name: *const std::ffi::c_char,
                value: *const std::ffi::c_void,
                size: usize,
                flags: std::ffi::c_int,
            ) -> std::ffi::c_int;
        }
        let mut value = 2u32.to_le_bytes().to_vec();
        for (tag, perm, id) in [
            (0x01u16, 7u16, u32::MAX),
            (0x02, 7, uid),
            (0x04, 7, u32::MAX),
            (0x10, 7, u32::MAX),
            (0x20, 5, u32::MAX),
        ] {
            value.extend_from_slice(&tag.to_le_bytes());
            value.extend_from_slice(&perm.to_le_bytes());
            value.extend_from_slice(&id.to_le_bytes());
        }
        let cpath = std::ffi::CString::new(path).unwrap();
        let name = std::ffi::CString::new("system.posix_acl_access").unwrap();
        // SAFETY: both names are NUL-terminated and VALUE outlives the call
        unsafe {
            setxattr(
                cpath.as_ptr(),
                name.as_ptr(),
                value.as_ptr().cast(),
                value.len(),
                0,
            ) == 0
        }
    }

    #[cfg(not(target_os = "linux"))]
    fn set_acl(_path: &str, _uid: u32) -> bool {
        false
    }
}
