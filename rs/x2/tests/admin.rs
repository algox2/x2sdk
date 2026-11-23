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
// Source: rs/x2/tests/admin.rs
//

//! Admin against a scripted gateway: each test runs an app on `x2::run` that
//! calls Admin at the login, and checks the command lines the gateway received
//! and the commands Admin reported ended.

mod gateway;

use std::time::Duration;

use gateway::Gateway;
use x2::{Admin, AdminEnd, AdminFail, Client, Event, Handler, Options, Refusal};

/// An app that sends its Admin calls at the login, collects the commands that
/// end, and leaves after WANT of them.
struct App {
    admin: Admin,
    calls: fn(&mut Admin, &mut Client),
    want: usize,
    ends: Vec<AdminEnd>,
}

impl Handler for App {
    fn event(&mut self, c: &mut Client, ev: Event<'_>) {
        if matches!(ev, Event::AuthOk { .. }) {
            (self.calls)(&mut self.admin, c);
        }
        self.ends.extend(self.admin.handle(ev));
        if self.ends.len() >= self.want {
            let _ = c.leave();
        }
    }
}

/// Runs an App with CALLS against GW until WANT commands end, and returns them.
fn run(gw: &Gateway, want: usize, calls: fn(&mut Admin, &mut Client)) -> Vec<AdminEnd> {
    let opts = Options {
        conn_backoff: Duration::ZERO,
        ..Options::new(&gw.addr)
    };
    let mut app = App {
        admin: Admin::new(),
        calls,
        want,
        ends: Vec::new(),
    };
    x2::run(&opts, &mut app, vec![]).unwrap();
    app.ends
}

// Send each Admin call, and check that each one sends its command line, that a
// command the cluster refuses ends with an AdminError carrying its stderr
// text, and that the others end with no error:
// 1. Make the gateway refuse the create of /public/missing/x.
// 2. At the login, call every Admin call, the refused create among them.
// 3. Check that the gateway received the six command lines in order.
// 4. Check that every command but the refused one ended with no error.
// 5. Check that the refused one ended with status 1 and the stderr text.
#[test]
fn admin_commands_end_with_the_cluster_verdict() {
    let gw = Gateway::start();
    gw.store.lock().unwrap().cmd_fail.push((
        "path /public/missing/x -create".into(),
        "path: parent path does not exist: /public/missing".into(),
    ));
    let ends = run(&gw, 6, |a, c| {
        let id = |c: &mut Client| c.request_id();
        let i = id(c);
        a.create_stream(c, i, "/public/orders").unwrap();
        let i = id(c);
        a.create_dir(c, i, "/public/eu").unwrap();
        let i = id(c);
        a.create_part(c, i, "/public/lb", 8).unwrap();
        let i = id(c);
        a.acl_add(c, i, "/public/orders", "bob", "+rw").unwrap();
        let i = id(c);
        a.acl_del(c, i, "/public/orders", "bob").unwrap();
        let i = id(c);
        a.create_stream(c, i, "/public/missing/x").unwrap();
    });
    let want = [
        "path /public/orders -create",
        "path /public/eu -create -t:dir",
        "path /public/lb -create -npart:8",
        "acl /public/orders -addperm:bob:+rw",
        "acl /public/orders -delperm:bob",
        "path /public/missing/x -create",
    ];
    assert_eq!(gw.store.lock().unwrap().cmds, want);
    assert_eq!(ends.len(), 6);
    for (k, e) in ends.iter().enumerate() {
        match &e.result {
            Ok(()) => assert!(k < 5, "the refused create ended with no error"),
            Err(AdminFail::Refused(err)) => {
                assert_eq!(k, 5, "command {} was refused: {err}", e.request_id.value);
                assert_eq!(err.status, 1);
                assert!(err.text.contains("parent path does not exist"), "{err}");
                assert_eq!(err.line, want[5]);
            }
            Err(other) => panic!("command {k} ended with {other}"),
        }
    }
}

// Lose the connection while a command waits for its answer, and check that the
// command ends as lost:
// 1. Make the gateway cut the connection at the next command, unanswered.
// 2. At the login, create a stream.
// 3. Check that the gateway received the create.
// 4. Check that the create ended as AdminFail::Lost.
#[test]
fn admin_ends_a_command_lost_with_its_connection() {
    let gw = Gateway::start();
    gw.store.lock().unwrap().cut_cmd = true;
    let ends = run(&gw, 1, |a, c| {
        let id = c.request_id();
        a.create_stream(c, id, "/public/orders").unwrap();
    });
    assert_eq!(
        gw.store.lock().unwrap().cmds,
        ["path /public/orders -create"]
    );
    assert_eq!(ends.len(), 1);
    assert_eq!(ends[0].result, Err(AdminFail::Lost));
}

// Send a second command under the id of a command in flight, and check that
// Admin refuses it before sending:
// 1. At the login, create a stream, then create a directory under the same id.
// 2. Check that the second call returns the refusal in_use.
// 3. Check that the gateway received only the create of the stream.
// 4. Check that one command ended, with no error.
#[test]
fn admin_refuses_an_id_in_flight() {
    let gw = Gateway::start();
    let ends = run(&gw, 1, |a, c| {
        let id = c.request_id();
        a.create_stream(c, id, "/public/orders").unwrap();
        let r = a.create_dir(c, id, "/public/eu").unwrap_err();
        assert_eq!(r.why, Refusal::why_in_use);
    });
    assert_eq!(
        gw.store.lock().unwrap().cmds,
        ["path /public/orders -create"]
    );
    assert_eq!(ends.len(), 1);
    assert_eq!(ends[0].result, Ok(()));
}

// Answer a command with stderr text and status 0, as x2gw answers a command
// that prints a notice, and check that the command ends with no error:
// 1. Make the gateway print a notice on stderr for the create, with status 0.
// 2. At the login, create a stream.
// 3. Check that the create ended with no error.
#[test]
fn admin_ends_a_command_with_a_notice_and_status_0_with_no_error() {
    let gw = Gateway::start();
    gw.store.lock().unwrap().cmd_note.push((
        "path /public/orders -create".into(),
        "path: /public/orders already exists".into(),
    ));
    let ends = run(&gw, 1, |a, c| {
        let id = c.request_id();
        a.create_stream(c, id, "/public/orders").unwrap();
    });
    assert_eq!(ends.len(), 1);
    assert_eq!(ends[0].result, Ok(()));
}
