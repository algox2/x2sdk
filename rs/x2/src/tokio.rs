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
// Source: rs/x2/src/tokio.rs
//

//! The loop as a tokio future: [`run`] runs the same loop as [`crate::run`],
//! and awaits where the blocking one sleeps.
//!
//! The loop's turns and the app's handler and input functions run on the task
//! that awaits `run`, one at a time, so they still never block.  Between turns
//! with nothing to do, the task awaits the loop's bell or the next tick, and
//! after a run of busy turns it yields, so the runtime's other tasks go on.
//! The connection's reader and writer, a dial and a line input run on threads
//! of their own, as in the blocking loop, and only move bytes.  The future is
//! Send when the app is, so a multi-threaded runtime may spawn it.

use crate::client::Handler;
use crate::run::{Input, Loop, Turn};
use crate::{Error, Options};

/// The busy turns after which the loop yields to the runtime.
const BUSY_TURNS: u32 = 64;

/// Runs the loop on the awaiting task: starts the x2cli library with the
/// options OPTS, and then takes the connection's frames, the timer and the
/// app's INPUTS in the order they arrive, handing APP every event, until the
/// x2cli library ends.  Returns what [`crate::run`] returns.  Call it from
/// inside a tokio runtime with the time driver enabled.
pub async fn run<A: Handler>(
    opts: &Options,
    app: &mut A,
    inputs: Vec<Input<A>>,
) -> Result<(), Error> {
    let mut lp = Loop::new(opts, app, inputs)?;
    let shared = lp.shared.clone();
    let mut busy = 0;
    loop {
        match lp.turn() {
            Turn::Busy => {
                busy += 1;
                if busy >= BUSY_TURNS {
                    busy = 0;
                    ::tokio::task::yield_now().await;
                }
            }
            Turn::Idle(t) => {
                busy = 0;
                let _ = ::tokio::time::timeout(t, shared.notify.notified()).await;
            }
            Turn::Over => return lp.result(),
        }
    }
}
