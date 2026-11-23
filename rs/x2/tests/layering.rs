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
// Source: rs/x2/tests/layering.rs
//

//! The boundary between the client's two layers (txt/rule/sdk.md): the x2cli
//! library imports nothing from the loop, and holds no socket, clock or
//! thread.  Rust lets any module of a crate name any other, so this test reads
//! the x2cli library's source and refuses a path that reaches past the
//! generated codecs, the stream id axes and the parts of std that hold no IO.

/// The paths the x2cli library may name: the generated codecs, the stream id
/// axes the loop and the x2cli library share, and the parts of std that hold
/// no socket, clock or thread.
const ALLOWED: [&str; 9] = [
    "x2gen::",
    "lib_x2prot::",
    "algo_lib::",
    "crate::streamid::",
    "std::borrow::Cow",
    "std::collections::",
    "std::fmt",
    "std::mem::",
    "std::error::",
];

/// Returns the code of SRC with its comments taken out, line by line.
fn code(src: &str) -> String {
    src.lines()
        .map(|l| l.split("//").next().unwrap_or(""))
        .collect::<Vec<_>>()
        .join("\n")
}

/// Returns each path of SRC that the x2cli library may not name: every path
/// under std, crate, super or tokio outside ALLOWED, and every use of another
/// crate than x2gen, lib_x2prot and algo_lib.  algo_lib reads the ssim row an
/// appmsg ask is answered with and formats a time it is given without reading
/// the clock; lib_x2prot computes a layout's id.
fn violations(src: &str) -> Vec<String> {
    let code = code(src);
    let mut ret = Vec::new();
    for root in ["std::", "crate::", "super::", "tokio::"] {
        let mut from = 0;
        while let Some(at) = code[from..].find(root) {
            let at = from + at;
            let ident = at > 0 && code[..at].ends_with(|c: char| c.is_alphanumeric() || c == '_');
            let path: String = code[at..]
                .chars()
                .take_while(|c| c.is_alphanumeric() || *c == '_' || *c == ':')
                .collect();
            if !ident && !ALLOWED.iter().any(|a| path.starts_with(a)) {
                ret.push(path);
            }
            from = at + root.len();
        }
    }
    for stmt in code.split(';') {
        let stmt = stmt.trim();
        if let Some(path) = stmt.strip_prefix("use ") {
            let known = [
                "x2gen",
                "lib_x2prot",
                "algo_lib",
                "std",
                "crate",
                "super",
                "self",
            ];
            if !known.iter().any(|k| path.starts_with(k)) {
                ret.push(path.to_string());
            }
        }
    }
    ret
}

// Check that the check refuses what it is there to refuse: a socket, a clock,
// a thread, a module of the loop and another crate; and that it takes the
// paths the x2cli library names.
#[test]
fn the_check_refuses_io_and_the_loop() {
    for bad in [
        "use std::net::TcpStream;",
        "let t = std::time::Instant::now();",
        "use std::thread;",
        "use crate::run::Loop;",
        "use crate::client::Client;",
        "use tokio::net::TcpStream;",
        "use libc::poll;",
    ] {
        assert!(!violations(bad).is_empty(), "{bad} passed");
    }
    let good = "use x2gen::x2::{Seqmsg};\nuse crate::streamid::{part_of};\n\
                use std::collections::{BTreeMap, HashMap};\nuse std::fmt;\n\
                let x = std::mem::take(&mut y); // std::net in a comment\n";
    assert_eq!(violations(good), Vec::<String>::new());
}

// Read the x2cli library's source, and check that it names no path past the
// generated codecs, the stream id axes and std's collections, fmt, mem and
// error.
#[test]
fn the_x2cli_library_reaches_no_io_and_no_loop() {
    let path = concat!(env!("CARGO_MANIFEST_DIR"), "/src/x2cli.rs");
    let src = std::fs::read_to_string(path).unwrap();
    assert_eq!(violations(&src), Vec::<String>::new());
}
