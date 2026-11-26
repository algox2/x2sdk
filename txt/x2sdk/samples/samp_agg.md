## samp_agg: counting clicks per window
<a href="#samp_agg-counting-clicks-per-window"></a>
A web site wants to know how many clicks each page gets in every fifteen seconds
of the day.  Clicks reach the counter out of order.  The counter itself crashes
and restarts.  The counts must come out the same either way.  Flink's
ClickEventCount is the standard example of this job.  samp_agg is the same job
written as an X2 reader, in about 160 lines of C++.

Two libraries do the work.  [lib_agg](/txt/lib/lib_agg/README.md) keeps the
windows and decides when each one closes.  `lib_x2cli` connects to the cluster,
reads the input, writes the output and takes the checkpoints.  The sample adds
the click and window messages, and three hooks that join the two libraries.  The
options are in the [tool reference](/txt/exe/samp_agg/README.md).

### Running it
<a href="#running-it"></a>
Start a local X2 ([README](/txt/x2sdk/guides/local.md#starting-a-local-x2)).  Create
the input, the output and the snapshot stream, and start the reader as a
userproc.  In the Docker image a userproc needs a seccomp profile that allows
it ([README](/txt/x2sdk/guides/local.md#userprocs-in-docker)).

```bash
x2cli -r <<EOF
path /public/clicks /public/clickstat /public/clickstate -create
userproc clicks -t:native-api -maxrestart:3 -create -cmd:'samp_agg -in:/public/clicks -out:/public/clickstat -cut:/cut/clicks -snap:/public/clickstate -ckpt_every:2'
EOF
```

Publish three clicks.  The third is stamped past the first window, so it closes
that window:

```bash
x2write -payload:x2msg /public/clicks <<EOF
ams.SampAggClickMsg  time:2026-01-05T03:00:01  page:/help
ams.SampAggClickMsg  time:2026-01-05T03:00:03  page:/home
ams.SampAggClickMsg  time:2026-01-05T03:00:20  page:/help
EOF
x2read /public/clickstat@0..eof -format:ssim -q
```

The reader writes one window message per page:

```
ams.SampAggWindowMsg  start:2026-01-05T03:00:00  end:2026-01-05T03:00:15  count:1  page:/help
ams.SampAggWindowMsg  start:2026-01-05T03:00:00  end:2026-01-05T03:00:15  count:1  page:/home
```

### The reader is a userproc
<a href="#the-reader-is-a-userproc"></a>
`userproc -create -t:native-api` asks the cluster to run the command on a node.
The process attaches to a gateway over shared memory and is then a full X2
client.  The cluster restarts it when it dies, up to `-maxrestart` times.
[userproc.md](/txt/x2/userproc.md) describes both.

### Main declares the streams and the hooks
<a href="#main-declares-the-streams-and-the-hooks"></a>
`Main` creates the aggregation from the command line.  It then tells lib_x2cli
which streams the reader stands on, and which hooks to call:

```c++
inline-command: src_ed -where:name:samp_agg.Main -text
// Userproc entry point: create the aggregation from the command line, declare the reader's
// streams, bring up the native-api client, and let MainLoop drive the sequence until killed.
void samp_agg::Main() {
    command::samp_agg &cmd = _db.cmdline;
    u32 slide_ms = cmd.slide_ms ? cmd.slide_ms : cmd.size_ms;
    algo::UnDiff bound = algo::UnDiffMsecs(cmd.bound_ms);
    algo::UnDiff lateness = algo::UnDiffMsecs(cmd.lateness_ms);
    _db.p_agg = cmd.gap_ms
        ? &lib_agg::CreateSessionAgg("clicks", algo::UnDiffMsecs(cmd.gap_ms), bound, lateness)
        : &lib_agg::CreateAgg("clicks", algo::UnDiffMsecs(cmd.size_ms), algo::UnDiffMsecs(slide_ms), bound, lateness);
    lib_x2cli::Init();
    lib_x2cli::_db.cmdline.procname = "samp_agg";
    lib_x2cli::_db.cmdline.quiet = true;
    lib_x2cli::_db.cmdline.conn_max_retry = cmd.conn_max_retry;
    lib_x2cli::_db.cmdline.conn_backoff = cmd.conn_backoff;
    // a reader started outside a userproc names its login, because its cut's seals need a principal
    lib_x2cli::SetCred(cmd.user, cmd.r, cmd.token);
    lib_x2cli::CkptInit(cmd.cut, cmd.snap);
    samp_agg::_db.c_out = ch_N(cmd.out) > 0 ? &lib_x2cli::CkptAddOutput(cmd.out) : NULL;
    lib_x2cli::CkptAddInput(cmd.in);
    lib_x2cli::h_ckpt_reset_Set2(_db, CkptResetCb);
    lib_x2cli::h_ckpt_state_Set2(_db, CkptStateCb);
    lib_x2cli::h_ckpt_input_Set2(_db, CkptInputCb);
    lib_x2cli::h_ckpt_snap_Set2(_db, SnapCb);
    lib_x2cli::h_auth_ok_Set0(AuthOkCb);
    lib_x2cli::BeginConnect(cmd.proc);
    lib_ams::MetricStdEnable(&_db.trace, tempstr() << _db.trace);
    lib_ams::TracefldToMetric(&lib_x2cli::_db.trace, tempstr() << lib_x2cli::_db.trace);
    samp_agg::MainLoop();
}
```

`CkptInit` names the cut entry and the snapshot stream.  `CkptAddInput` names
the input, and `CkptAddOutput` the output.  None of them opens anything.  The opens happen when
the gateway accepts the client, which calls `AuthOkCb`, which calls `CkptBegin`.

`CkptBegin` asks the cut entry for the cut that it holds.  A cut names a
position in every input and a snapshot of the reader's state.  The library reads
the snapshot back through `CkptStateCb`, one record at a time.  Then it reads
the input from the cut's position through `CkptInputCb`.  The first run finds no
cut, so it starts with empty state at the start of the input.
[checkpoint.md](/txt/x2/checkpoint.md) describes cuts and snapshots.

### From a click to a window message
<a href="#from-a-click-to-a-window-message"></a>
`CkptInputCb` runs once per input record:

```c++
inline-command: src_ed -where:name:samp_agg.CkptInputCb -text
// h_ckpt_input hook: read one record and emit what it caused.
//
// With -delay_ms every record moves the clock first: a record sequenced at T says no later
// click is stamped below T less the delay, and a time marker says only that.  So the clock
// moves while clicks stop, which closes the last window of a page that went quiet.
//
// A click too late for its window is emitted as a late message.  Then every window the
// record fired is emitted in firing order: windows the clock just passed, or the click's
// own window firing again within the allowed lateness.
//
// A checkpoint every ckpt_every records is counted by the input position the checkpoint
// library keeps, so it falls at the same record in every run.
static void CkptInputCb(samp_agg::FDb &db, ams::MsgHeader &msg) {
    ams::SampAggClickMsg *click = ams::SampAggClickMsg_Castdown(msg);
    lib_agg::FAgg &agg = *db.p_agg;
    if (db.cmdline.delay_ms > 0) {
        lib_agg::AdvanceClock(agg, lib_x2cli::_db.c_ckpt->seq_time - algo::UnDiffMsecs(db.cmdline.delay_ms));
    }
    if (click) {
        algo::strptr page = ams::page_Getary(*click);
        if (!lib_agg::AddRecord(agg, page, click->time, 1)) {
            algo::ByteAry out;
            samp_agg::SampAggLateMsg_FmtByteAry(out, click->time, page);
            lib_x2cli::CkptEmit(samp_agg::_db.c_out, (ams::MsgHeader*)out.ary_elems);
        }
    }
    ind_beg(lib_agg::agg_zd_fire_curs, pane, agg) {
        algo::ByteAry out;
        samp_agg::SampAggWindowMsg_FmtByteAry(out, pane.key.start, lib_agg::GetPaneEnd(pane), pane.count, pane.key.group);
        lib_x2cli::CkptEmit(samp_agg::_db.c_out, (ams::MsgHeader*)out.ary_elems);
    }ind_end;
    lib_agg::Settle(agg);
    u32 every = db.cmdline.ckpt_every;
    u64 pos = lib_x2cli::_db.c_ckpt->c_cur->resume.value;
    if (every > 0 && pos % every == 0) {
        lib_x2cli::CkptNow();
    }
}
```

`AddRecord` counts the click in every window that contains it.  lib_agg refuses
a click whose windows have all closed, and the reader writes that click out as a
late message.  The aggregation's fire list then holds the windows that this
click closed.  The reader writes one window message for each.  `Settle` empties
the list.

`CkptEmit` publishes a record at a position that lib_x2cli counts itself.  So
the output position of each window is a function of how much input the reader
has read, and of nothing else.

### The clock comes from the records
<a href="#the-clock-comes-from-the-records"></a>
A window closes when a click arrives stamped `-bound_ms` past the window's end.
The clock is the latest event time that the reader has seen, so it moves only
when clicks arrive.  No line of the sample reads the wall clock.

A page that goes quiet leaves its last window open.  Give the input stream time
markers, and give the reader `-delay_ms`, to close it anyway:

```bash
echo 'path /public/clicks -update -markerms:1000' | x2cli -r
```

The cluster now adds a time marker after each second without a record.  A record
carries two times: `event_time`, which its producer stamped, and `seq_time`,
which the cluster stamped when the record got its position.  With `-delay_ms:D`,
every record whose `seq_time` is T moves the clock to T less D.  The `seq_time`
is a field of the record, so a replay reads the same value.  Clicks must
then carry event times close to the time they are published, or they arrive
late.  A stream with markers refuses positional publishes, since a marker takes
a position that the publisher never saw.

### A checkpoint writes the state and moves the cut
<a href="#a-checkpoint-writes-the-state-and-moves-the-cut"></a>
Every `-ckpt_every` input records, the reader calls `CkptNow`.  The library
calls `SnapCb`, which writes the clock and every open window as records of the
snapshot stream.  Then the library takes a new cut beside the input position.
Once the cluster has settled the snapshot, the library points the cut entry at
the cut, and the cluster may free the input below that position.

### A restart writes the records again at the same positions
<a href="#a-restart-writes-the-records-again-at-the-same-positions"></a>
Kill the reader after it has read past its last checkpoint.  The supervisor
starts it again, and the new process resumes from the cut.  It reads clicks that
it has already counted and writes windows that the output already holds.  Each
lands at the position it took the first time.  The gateway drops a publish below
the output's end, so the output holds one copy of each window
([idempotency.md](/txt/x2/idempotency.md)).

The `userproc_app.outage` x2test (step aggkill) asserts this property.  It kills one reader after every
chunk of input, leaves its twin alone, and requires the two outputs to match.

### A shadow compares a new build with production
<a href="#a-shadow-compares-a-new-build-with-production"></a>
The same property lets a second copy check a new build.  Run the reader's own
command line with `shadow:Y` in its `-proc`.  It resumes from the cut, replays
the input, and writes nothing to the cluster.  It writes the stored output and
its own output to two files, and diffs them
([checkpoint.md](/txt/x2/checkpoint.md#shadowing-a-reader)).  The `aggshadow`
x2test runs one.

### The X2 features it uses
<a href="#the-x2-features-it-uses"></a>
| feature                        | in samp_agg                     | read about it in |
| ------------------------------ | ------------------------------- | ---------------- |
| native-api userproc            | `userproc clicks -t:native-api` | [userproc.md](/txt/x2/userproc.md) |
| cut, snapshot and resume       | `CkptInit`, the three hooks     | [checkpoint.md](/txt/x2/checkpoint.md) |
| output at positions it counts  | `CkptEmit`                      | [idempotency.md](/txt/x2/idempotency.md) |
| a clock taken from the records | the click's `time`, `seq_time`  | [lib_x2cli](/txt/lib/lib_x2cli/README.md) |
| time markers                   | `path -update -markerms`        | [path](/txt/protocol/x2cmd/path.md) |
| shadow run                     | `-proc:...,shadow:Y`            | [checkpoint.md](/txt/x2/checkpoint.md#shadowing-a-reader) |
| windows over event time        | lib_agg                         | [lib_agg](/txt/lib/lib_agg/README.md) |

### Making it yours
<a href="#making-it-yours"></a>
- Replace the click with your own record.  Define its message type and change
  the castdown in `CkptInputCb`.
- Sum a value instead of counting.  The last argument of `AddRecord` is the
  value that the window adds.  Each window keeps both a count and a sum.
- Keep other state.  Whatever `SnapCb` writes, `CkptStateCb` reads back, so the
  two change together.
- Read several inputs.  Call `CkptAddInput` once per input.  The record that
  names the current input tells the hook which one a record came from.  Two
  inputs arrive in no fixed order, so the output is a function of the input only
  when each output record depends on one input
  ([checkpoint.md](/txt/x2/checkpoint.md#which-processes-can-be-checkpointed)).
