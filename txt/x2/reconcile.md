## Reconciliation: a sink's count against the stream's
<a href="#reconciliation-a-sink-s-count-against-the-stream-s"></a>
**Status: implemented.**  The sink counter contract below is the interface a sink
implements; the count_mismatch alarm and the reconciliation panel read it.
samp_sink, a sink with no target, implements it in the tree.

A sink is a reader that writes a stream's records to a target outside X2, such
as a database table.  A sink loses records when it moves its position past them
and never writes them: its lag reads 0, and the stream holds every record.
Comparing the stream's count with the sink's count finds the loss, and the
contract makes that comparison continuous.

### The contract
<a href="#the-contract"></a>

A sink is a userproc.  It publishes, with `lib_ams::MetricDef`, one series of
each counter per input stream, keyed `<userproc>.<metric>/<stream path>`, and
`commit_pos` adds `@<cut entry path>` when the sink holds a cut entry on the
stream.  The monitor splits the key exactly: a userproc name holds no `/` and a
path holds no `@`.  The series carry no label tuple, so they stay off the
Prometheus page, since a label names a bounded set and a stream is none
(rule lib_ams.labelset); the `metric` command and x2ui read them by key.  A
caller reads the series only with r on `/sys/cap/metric`, as any metric
reported per stream, and sees a count_mismatch alarm only where it sees the
stream and the cut entry.

| Metric           | Type    | Meaning |
| ---------------- | ------- | ------- |
| `first_pos`      | gauge   | the position of the sink's first record since its start |
| `commit_pos`     | gauge   | the stream position below which every record landed or was rejected |
| `commit_records` | gauge   | the positions below `commit_pos` the sink accounted for |
| `records_read`   | counter | records read from the stream |
| `rows_committed` | counter | rows the target accepted |
| `rows_rejected`  | counter | rows the sink sent to its reject stream, or dropped as refused |
| `rows_unacked`   | gauge   | rows made that have not landed |

- `commit_records` counts the positions below `commit_pos` the sink passed,
  whatever message each holds: a record once every row it made landed or was
  rejected, so a refusal never reads as a loss, and any other message, which
  makes no row, with the commit that passes it.  A position the sink's reader
  library consumed without delivering it, an `x2.SnapReqMsg`, counts there as
  well.  The sink tells no message type apart for this count: a time marker, a
  Kafka transaction marker and a record of a transaction aborted later each
  take a position, and the commit that passes it counts it.
- The sink sets `commit_pos` and `commit_records` together, at each commit.
- A record makes one row or more, so the check reads records; the row counters
  feed the panel.
- A sink that holds a cut entry on the stream never moves the cut past
  `commit_pos`: every checkpoint commits, the one its reader library takes on an
  `x2.SnapReqMsg` included.
- A sink names each input by the stream's own path; the monitor reads a series
  named by a link as clear.
- A sink reads as a user who sees every record of the stream.

### The check
<a href="#the-check"></a>

count_mismatch, in the monitor, raises while either of two statements fails for
longer than the alarm's `raisesec`:

- the sink accounted for every position it passed since it started:
  `commit_pos - first_pos == commit_records`;
- the sink's cut stays at or below `commit_pos`, since a cut past it lets
  retention free records that never landed.

The counters start at 0 at each process start, and the sink sets `first_pos`
and `commit_pos` at its first record, so the monitor judges a stream once its
`records_read` is above 0, whenever the monitor first looks.  The metrics reach the monitor as separate
messages, so a reading between two of them fails for an instant, which
`raisesec` absorbs.

### What the check skips
<a href="#what-the-check-skips"></a>

A compact topic answers nothing at a superseded key, so a sink of one skips
positions it never receives; the check skips a stream of a compact topic.
Retention needs no exception, since the check compares movements.
