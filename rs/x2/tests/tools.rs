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
// Source: rs/x2/tests/tools.rs
//

//! The Rust tools as programs against the scripted gateway: each test starts a
//! tool with a command line as atf_x2 writes one, and checks what it printed.

mod gateway;

use std::io::{BufRead, BufReader};
use std::process::{Command, Stdio};
use std::sync::mpsc;
use std::thread;
use std::time::{Duration, Instant};

use gateway::Gateway;

/// The fields of one report.x2read line, in order, each its name and its value.
type Report = Vec<(String, String)>;

/// Returns the fields of LINE when it is a report.x2read line.
fn report(line: &str) -> Option<Report> {
    let mut parts = line.split("  ");
    if parts.next()? != "report.x2read" {
        return None;
    }
    let fields = parts.map(|p| {
        let (k, v) = p.split_once(':').unwrap_or((p, ""));
        (k.to_string(), v.to_string())
    });
    Some(fields.collect())
}

/// Returns the value of field NAME of the report REP, empty when it has none.
fn field<'a>(rep: &'a Report, name: &str) -> &'a str {
    rep.iter()
        .find(|(k, _)| k == name)
        .map_or("", |(_, v)| v.as_str())
}

/// Read with -progress, and check that the reports print at the interval with
/// the C++ x2read's fields, and that the final one counts the whole run:
/// 1. Put records a to c on the stream, and read @..5 with -progress:0.05, so
///    the read waits past the eof for two more.
/// 2. Wait for two progress reports with tot_msgs:3, and check that the
///    second one's msg_sec is 0, since no message came in its interval.
/// 3. Put d and e.  The gateway sends them when the client's next heartbeat
///    arrives, and the read ends at 5.
/// 4. Check that the tool exits 0, that every report carries the C++ fields in
///    their order and names the read, and that elapsed never falls.
/// 5. Check that the final report counts 5 messages, one login and no lost
///    connection, and that its msg_sec runs over the whole run.
#[test]
fn x2read_prints_progress_reports() {
    let gw = Gateway::start();
    {
        let mut st = gw.store.lock().unwrap();
        st.hb = true;
        st.recs.extend(records(&["a", "b", "c"]));
    }
    let (mut child, rx) = start_reader(&gw, &["-q", "-format:none", "-progress:0.05", "/t@..5"]);
    let mut reps: Vec<Report> = vec![];
    let deadline = Instant::now() + Duration::from_secs(5);
    let at3 = |reps: &[Report]| -> Vec<Report> {
        reps.iter()
            .filter(|r| field(r, "tot_msgs") == "3")
            .cloned()
            .collect()
    };
    while at3(&reps).len() < 2 {
        let left = deadline.saturating_duration_since(Instant::now());
        let Ok(line) = rx.recv_timeout(left) else {
            let _ = child.kill();
            panic!("no two progress reports at tot_msgs:3: {reps:?}");
        };
        reps.extend(report(&line));
    }
    assert_eq!(field(&at3(&reps)[1], "msg_sec"), "0", "{reps:?}");
    gw.store.lock().unwrap().recs.extend(records(&["d", "e"]));
    // the channel disconnects once the tool's stdout ends
    while let Ok(line) = rx.recv_timeout(Duration::from_secs(5)) {
        reps.extend(report(&line));
    }
    let status = child.wait().unwrap();
    assert!(status.success(), "the tool exited {status}");
    let order = [
        "id",
        "stream",
        "gw",
        "msg_sec",
        "mb_sec",
        "tot_bytes",
        "tot_msgs",
        "elapsed",
        "time",
        "n_connect",
        "n_disconnect",
    ];
    let mut prev = 0.0;
    for rep in &reps {
        let names: Vec<&str> = rep.iter().map(|(k, _)| k.as_str()).collect();
        assert_eq!(names, order);
        assert_eq!(field(rep, "id"), "x2write-0-0");
        assert_eq!(field(rep, "stream"), "/t@..5");
        assert_eq!(field(rep, "gw"), gw.addr);
        let elapsed: f64 = field(rep, "elapsed").parse().unwrap();
        assert!(elapsed >= prev, "elapsed fell from {prev} to {elapsed}");
        prev = elapsed;
    }
    let last = reps.last().unwrap();
    assert_eq!(
        (
            field(last, "tot_msgs"),
            field(last, "n_connect"),
            field(last, "n_disconnect")
        ),
        ("5", "1", "0"),
        "{last:?}"
    );
    let rate: f64 = field(last, "msg_sec").parse().unwrap();
    assert!(
        (rate * prev - 5.0).abs() < 0.01,
        "the final msg_sec {rate} over elapsed {prev} counts {} messages",
        rate * prev
    );
}

/// Returns TEXTS as records, each one x2.RawMsg.
fn records(texts: &[&str]) -> Vec<Vec<u8>> {
    texts.iter().map(|t| x2::raw_record(t.as_bytes())).collect()
}

/// Starts rsx2read against GW with ARGS, and returns the process and the
/// channel its stdout lines come on, which disconnects once stdout ends.
fn start_reader(gw: &Gateway, args: &[&str]) -> (std::process::Child, mpsc::Receiver<String>) {
    let mut child = Command::new(env!("CARGO_BIN_EXE_rsx2read"))
        .arg(format!("-gw:{}", gw.addr))
        .arg("-token:t")
        .args(args)
        .stdout(Stdio::piped())
        .spawn()
        .unwrap();
    let stdout = child.stdout.take().unwrap();
    let (tx, rx) = mpsc::channel();
    thread::spawn(move || {
        for line in BufReader::new(stdout).lines().map_while(Result::ok) {
            if tx.send(line).is_err() {
                break;
            }
        }
    });
    (child, rx)
}

/// Read two streams in one run, and check that each read takes its own range
/// and that the run ends once both ranges are read:
/// 1. Hold a to f on /t/a and g to j on /t/b.
/// 2. Read /t/a@..6 and /t/b@1..eof with -report.
/// 3. Check that the tool exits 0 and printed a to f and h to j once each.
/// 4. Check that the report counts the 9 messages and names both streams as
///    the command line does.
#[test]
fn x2read_reads_several_streams() {
    let gw = Gateway::start();
    {
        let mut st = gw.store.lock().unwrap();
        st.recs.extend(records(&["a", "b", "c", "d", "e", "f"]));
        st.more
            .push(("/t/b".to_string(), records(&["g", "h", "i", "j"])));
    }
    let (mut child, rx) = start_reader(&gw, &["-q", "-report", "/t/a@..6", "/t/b@1..eof"]);
    let mut lines: Vec<String> = vec![];
    while let Ok(line) = rx.recv_timeout(Duration::from_secs(5)) {
        lines.push(line);
    }
    let status = child.wait().unwrap();
    assert!(status.success(), "the tool exited {status}: {lines:?}");
    let reps: Vec<Report> = lines.iter().filter_map(|l| report(l)).collect();
    let mut data: Vec<&str> = lines
        .iter()
        .filter(|l| report(l).is_none())
        .map(String::as_str)
        .collect();
    data.sort();
    assert_eq!(data, ["a", "b", "c", "d", "e", "f", "h", "i", "j"]);
    assert_eq!(reps.len(), 1, "{lines:?}");
    assert_eq!(
        (field(&reps[0], "tot_msgs"), field(&reps[0], "stream")),
        ("9", "/t/a@..6,/t/b@1..eof")
    );
}

/// Send SIGTERM to a read that follows the tail, and check that it exits 0 and
/// prints the final report, as the C++ x2read does:
/// 1. Hold a to c, and read the stream with -progress:0.05 and -format:none.
/// 2. Wait for a progress report with tot_msgs:3, and send the tool SIGTERM.
/// 3. Check that the tool exits 0, and that its last report counts the 3
///    messages.
#[test]
fn x2read_ends_at_sigterm_with_the_report() {
    let gw = Gateway::start();
    gw.store
        .lock()
        .unwrap()
        .recs
        .extend(records(&["a", "b", "c"]));
    let (mut child, rx) = start_reader(&gw, &["-format:none", "-progress:0.05", "/t"]);
    let mut reps: Vec<Report> = vec![];
    let deadline = Instant::now() + Duration::from_secs(5);
    while !reps.iter().any(|r| field(r, "tot_msgs") == "3") {
        let left = deadline.saturating_duration_since(Instant::now());
        let Ok(line) = rx.recv_timeout(left) else {
            let _ = child.kill();
            panic!("no progress report at tot_msgs:3: {reps:?}");
        };
        reps.extend(report(&line));
    }
    let killed = Command::new("kill")
        .args(["-TERM", &child.id().to_string()])
        .status()
        .unwrap();
    assert!(killed.success());
    while let Ok(line) = rx.recv_timeout(Duration::from_secs(5)) {
        reps.extend(report(&line));
    }
    let status = child.wait().unwrap();
    assert!(status.success(), "the tool exited {status}");
    assert_eq!(field(reps.last().unwrap(), "tot_msgs"), "3", "{reps:?}");
}

/// Name a malformed key address and a well-formed one, and check that the tool
/// refuses each before it dials, on the path that refuses a bad range:
/// 1. Run the tool on `/public/kv[a`, which split_key_addr refuses.
/// 2. Check that it exits nonzero and prints `bad key address /public/kv[a` as
///    its x2read.error.
/// 3. Run the tool on `/public/kv[a]`, a key address the C++ x2read reads.
/// 4. Check that it exits nonzero and prints `key address /public/kv[a]: read
///    it with the C++ x2read` as its x2read.error.
/// 5. Run the tool on `/t@x..2`, and check that it prints `bad range x..2`, so
///    a range without a key part still takes that path.
/// 6. Run the tool on `/public/t@1x`, and check that it prints `bad range 1x`,
///    since a number in a range is decimal digits alone.
#[test]
fn x2read_refuses_a_key_address() {
    let cases = [
        ("/public/kv[a", "bad key address /public/kv[a"),
        (
            "/public/kv[a]",
            "key address /public/kv[a]: read it with the C++ x2read",
        ),
        ("/t@x..2", "bad range x..2"),
        ("/public/t@1x", "bad range 1x"),
    ];
    for (spec, want) in cases {
        let out = Command::new(env!("CARGO_BIN_EXE_rsx2read"))
            .args(["-gw:127.0.0.1:1", "-token:t", spec])
            .output()
            .unwrap();
        assert!(!out.status.success(), "{spec}: the tool exited 0");
        let stderr = String::from_utf8_lossy(&out.stderr);
        assert_eq!(
            stderr.trim_end(),
            format!("x2read.error {want:?}"),
            "{spec}"
        );
    }
}
