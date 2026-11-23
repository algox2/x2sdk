## lib_agg - Stream windows and aggregations: panes keyed by group, fired by event time
<a href="#lib_agg"></a>
lib_agg counts and sums records per group over windows of event time.  A
reader creates an aggregation of fixed windows, with a window size and the slide
between window starts (equal to the size for tumbling windows), or of session
windows, with the gap of quiet that closes a session.  Either kind takes an
out-of-order bound and an allowed lateness, then adds each record with its group, event time and value.
A record counts in every fixed window that contains it, and a session record
extends its group's session, or merges two sessions it falls between.  After each record, the
aggregation's fire list holds the windows the reader
has to emit.  The reader walks the list, emits each window, and calls `Settle`.

A window closes when the latest event time seen passes its end by the bound, so
the result depends only on the records and their order.  A record too late for
its window is refused, and the reader decides what to do with it.  The
aggregation's windows and clock can be written to a snapshot and restored, and
the restored copy fires exactly as the original would.

[The rule file](/txt/rule/lib_agg.md) records the design decisions.
