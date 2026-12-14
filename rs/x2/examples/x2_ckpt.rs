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
// Source: rs/x2/examples/x2_ckpt.rs
//

//! Run an x2::Ckpt checkpoint reader over /public/ckin, and print what it
//! reads.  This is py/test/x2_ckpt.py on the Rust reader, and the rsckpt step of
//! x2test ckpt.func expects the lines pyx2.Ckpt prints.  The first run takes a
//! checkpoint after the fourth input and fails on the sixth.  The second run
//! resumes from that checkpoint and reads on from the fifth input.  After the
//! seventh it kills its own connection and publishes three more inputs, so it
//! resumes in place from the checkpoint again.  After the tenth it takes a last
//! checkpoint and stops itself with SIGTERM, which takes none.
//!
//! Each input also emits a row of the keyed view /public/ckview, the second
//! output, and the ninth deletes a row, so the view read at the end shows a row
//! that a resume lost, repeated or emitted out of order.
//!
//! Usage: x2_ckpt <gw> first|second <bindir> <token>, logging in with the
//! bearer token TOKEN.  The second run calls x2cli and x2write from BINDIR.

use std::io::Write;
use std::process::{Command, Stdio};
use std::time::Duration;

use x2::{Ckpt, CkptApp, CkptCx, Options, Rec};
use x2gen::Encode;
use x2gen::x2::KeyedMsg;

/// Returns the framed x2.KeyedMsg that sets KEY to VALUE, or deletes KEY.
fn keyed(key: &str, value: &[u8], delete: bool) -> Vec<u8> {
    let raw = x2::raw_record(value);
    let mut msg = KeyedMsg {
        key: key.as_bytes(),
        payload: if delete { &[] } else { &raw },
        ..Default::default()
    };
    msg.flags.set_del(delete);
    let mut ret = Vec::new();
    msg.encode_into(&mut ret);
    ret
}

/// Returns STATE as Python prints a list of strings, so this run prints the
/// lines pyx2's does.
fn pylist(state: &[String]) -> String {
    let items: Vec<String> = state.iter().map(|s| format!("'{s}'")).collect();
    format!("[{}]", items.join(", "))
}

/// Runs BIN with ARGS, feeding it INPUT, and returns its stdout.
fn run_tool(bin: &str, args: &[&str], input: &str) -> String {
    let mut child = Command::new(bin)
        .args(args)
        .stdin(Stdio::piped())
        .stdout(Stdio::piped())
        .stderr(Stdio::null())
        .spawn()
        .unwrap_or_else(|e| panic!("x2_ckpt: cannot run {bin}: {e}"));
    child
        .stdin
        .take()
        .unwrap()
        .write_all(input.as_bytes())
        .unwrap();
    let out = child.wait_with_output().unwrap();
    assert!(
        out.status.success(),
        "x2_ckpt: {bin} {args:?} failed: {}",
        out.status
    );
    String::from_utf8_lossy(&out.stdout).into_owned()
}

/// The scenario's app: the inputs read so far are its state.
struct App {
    first: bool,
    gw: String,
    bindir: String,
    state: Vec<String>,
    nread: usize,
    dropped: bool,
}

impl App {
    /// Kills this reader's connection, then publishes the last three inputs,
    /// which reach the reader only once it resumes.
    fn drop_conn(&mut self) {
        let x2cli = format!("{}/x2cli", self.bindir);
        let gw = format!("-gw:{}", self.gw);
        let conns = run_tool(&x2cli, &[&gw, "-r"], "conn % -lso -ssim\n");
        let conn = conns
            .lines()
            .filter(|line| line.contains("stream:/public/ckout"))
            .flat_map(|line| line.split_whitespace())
            .find_map(|w| w.strip_prefix("conn:"))
            .expect("x2_ckpt: no connection writes /public/ckout")
            .to_string();
        run_tool(&x2cli, &[&gw, "-r"], &format!("conn {conn} -kill\n"));
        let x2write = format!("{}/x2write", self.bindir);
        run_tool(
            &x2write,
            &[&gw, "-r", "-q", "-stream:/public/ckin"],
            "r7\nr8\nr9\n",
        );
        self.dropped = true;
        println!("dropped the connection");
    }
}

impl CkptApp for App {
    fn input(&mut self, cx: &mut CkptCx<'_>, rec: &Rec<'_>) {
        if self.nread == 0 {
            println!("first input {} {}", cx.stream(), rec.seq);
        }
        self.nread += 1;
        let data = String::from_utf8_lossy(rec.data).into_owned();
        self.state.push(data);
        let n = self.state.len();
        cx.emit(0, &x2::raw_record(format!("n={n}").as_bytes()));
        let key = format!("k{}", n % 3);
        cx.emit(1, &keyed(&key, rec.data, false));
        if n == 9 {
            cx.emit(1, &keyed(&key, b"", true));
        }
        if n == 4 {
            cx.checkpoint(self);
        }
        if self.first && n == 6 {
            cx.fail(format!("after {n} inputs"));
        }
        if !self.first && n == 7 && !self.dropped {
            self.drop_conn();
        }
        if !self.first && n == 10 {
            cx.checkpoint(self);
            let pid = std::process::id().to_string();
            run_tool("kill", &["-TERM", &pid], "");
        }
    }

    fn snap(&mut self, cx: &mut CkptCx<'_>) {
        cx.publish_snap(&x2::raw_record(self.state.join(",").as_bytes()));
        println!("snapshot after {}", self.state.len());
    }

    fn state(&mut self, rec: &Rec<'_>) {
        self.state = String::from_utf8_lossy(rec.data)
            .split(',')
            .map(String::from)
            .collect();
        println!("restored {}", pylist(&self.state));
    }

    fn reset(&mut self) -> bool {
        self.state.clear();
        self.nread = 0;
        println!("reset");
        true
    }

    fn log(&mut self, tag: &str, attrs: &[(&str, String)]) {
        let attrs: String = attrs.iter().map(|(k, v)| format!("  {k}:{v}")).collect();
        println!("x2.{tag}{attrs}");
    }
}

fn main() {
    let args: Vec<String> = std::env::args().collect();
    assert!(
        args.len() == 5,
        "usage: x2_ckpt <gw> first|second <bindir> <token>"
    );
    let app = App {
        first: args[2] == "first",
        gw: args[1].clone(),
        bindir: args[3].clone(),
        state: Vec::new(),
        nread: 0,
        dropped: false,
    };
    let mut ck = Ckpt::new(
        "/cut/rsck",
        "/public/ckstate",
        &["/public/ckin"],
        &["/public/ckout", "/public/ckview"],
        app,
    );
    let mut opts = Options::new(&args[1]);
    opts.token = Some(args[4].clone());
    opts.conn_backoff = Duration::from_millis(500);
    match ck.run(&opts, vec![]) {
        Ok(()) => println!("stopped {}", pylist(&ck.app.state)),
        Err(e) => println!("crashed {e}"),
    }
}
