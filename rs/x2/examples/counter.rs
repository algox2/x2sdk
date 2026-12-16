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
// Source: rs/x2/examples/counter.rs
//

//! counter is a reader that survives a restart.  It reads a stream of numbers,
//! one per record, and keeps their count and their sum.  After every second
//! input it writes `n=<count> sum=<sum>` to its output stream.  After every
//! `--ckpt-every` inputs it takes a checkpoint: it writes its state to the
//! snapshot stream, and the cluster records the input position that the state
//! accounts for.  A restarted counter loads that state and reads on from that
//! position, so its output is the output of a run that never stopped.
//!
//!   counter [--gw host:port] [--in path] [--out path] [--snap path] [--cut path] [--ckpt-every n]
//!
//! Run by hand, it dials the gateway that `--gw` names.  Run as a native-api
//! userproc, it takes the `-proc:` argument that x2sup appends and needs no
//! `--gw`.  The streams must exist.

use std::process::ExitCode;

use x2::{Ckpt, CkptApp, CkptCx, Options, Rec};

/// The reader's state, and how often it takes a checkpoint.
struct Counter {
    n: u64,
    sum: u64,
    ckpt_every: u64,
}

impl CkptApp for Counter {
    /// Takes one input record: count it, add it, and write the pair after
    /// every second one.
    fn input(&mut self, cx: &mut CkptCx<'_>, rec: &Rec<'_>) {
        let text = String::from_utf8_lossy(rec.data);
        self.n += 1;
        self.sum = self
            .sum
            .saturating_add(text.trim().parse::<u64>().unwrap_or(0));
        if self.n.is_multiple_of(2) {
            let line = format!("n={} sum={}", self.n, self.sum);
            cx.emit(0, &x2::raw_record(line.as_bytes()));
        }
        if self.n.is_multiple_of(self.ckpt_every) {
            cx.checkpoint(self);
        }
    }

    /// Writes the whole state to the snapshot stream.
    fn snap(&mut self, cx: &mut CkptCx<'_>) {
        let line = format!("{} {}", self.n, self.sum);
        cx.publish_snap(&x2::raw_record(line.as_bytes()));
    }

    /// Takes the state record of the checkpoint that the reader resumes from.
    fn state(&mut self, rec: &Rec<'_>) {
        let text = String::from_utf8_lossy(rec.data);
        let mut words = text.split(' ').map(|w| w.parse::<u64>().unwrap_or(0));
        self.n = words.next().unwrap_or(0);
        self.sum = words.next().unwrap_or(0);
    }

    /// Empties the state before a resume.
    fn reset(&mut self) -> bool {
        self.n = 0;
        self.sum = 0;
        true
    }
}

/// Returns the value after NAME among ARGS, or DFLT.
fn arg(args: &[String], name: &str, dflt: &str) -> String {
    let at = args.iter().position(|a| a == name);
    at.and_then(|i| args.get(i + 1))
        .cloned()
        .unwrap_or_else(|| dflt.to_string())
}

fn main() -> ExitCode {
    let args = x2::args();
    let app = Counter {
        n: 0,
        sum: 0,
        ckpt_every: arg(&args, "--ckpt-every", "4").parse().unwrap_or(4).max(1),
    };
    let mut ck = Ckpt::new(
        &arg(&args, "--cut", "/cut/counter"),
        &arg(&args, "--snap", "/public/numbers_state"),
        &[&arg(&args, "--in", "/public/numbers")],
        &[&arg(&args, "--out", "/public/numbers_out")],
        app,
    );
    let mut opts = Options::new(&arg(&args, "--gw", ""));
    opts.proc = x2::proc_arg();
    match ck.run(&opts, vec![]) {
        Ok(()) => ExitCode::SUCCESS,
        Err(e) => {
            eprintln!("counter: {e}");
            ExitCode::FAILURE
        }
    }
}
