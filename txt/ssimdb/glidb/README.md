## glidb - gli db: the tables gli reads about the gitlab project it addresses


### glidb.apifld
<a href="#glidb-apifld"></a>

The fields `gli`, `glci` and `glserver` read off a gitlab record, named as
`<table>/<path>`.  A capture keeps these and drops everything else, which is what
keeps a recorded fixture small enough to read and free of anything nobody asked
for.  A tool that starts reading a new field adds a row here.

### glidb.flake
<a href="#glidb-flake"></a>

The log signatures that mark a failed CI job as a flake.  `glmr -babysit` retries
a failed job when a line of the last forty lines of its log matches the SQL regx
`match` of a row, while the job's slot has failed three times or fewer.  A
failure that matches no row exits the loop as `event:jobfail`, so a model
session reads the log.  Add a row for a transient cause that recurs: a network
or fetch timeout, a dropped connection.

### glidb.rebasefile
<a href="#glidb-rebasefile"></a>

How the publish of `glmr -babysit` resolves a conflict in a file a tool writes, so
the rebase goes on with no person.  The first row whose SQL pattern `rebasefile`
matches the conflicted path resolves it: `theirs` takes the branch's side, and `set`
keeps the rows of both sides.  A generated file needs no row: the `genpath` of the
`atfdb.citest` that writes it names it, and gli regenerates it.  The row's `then` command runs from the top of the checkout once the file is
resolved, as `update-gitfile` rebuilds the file list.  A conflict in a file no row
names ends the run as `event:conflict`, for a model session or a person.

### glidb.apimoment
<a href="#glidb-apimoment"></a>

The names gitlab spells a moment under, in any of its tables: `created_at`,
`updated_at`, `started_at`, `finished_at`, `merged_at`, `contacted_at`.  `glserver`
serves a recorded fixture and slides every moment in it forward to the wall clock, so
that a span a tool reads off the recording is the span the recording was captured
with; this table is what tells it which values are moments.

The key is a field name rather than a `<table>/<path>` pair, because moment-ness is a
property of the name across every table gitlab answers with.  It also reaches the
moments no per-table list enumerates: a note under `discussions` carries a
`created_at`, and the fixture keeps the notes whole rather than field by field.

A name that is absent is left alone, which is the point of naming them at all.  A
milestone's `start_date` and `due_date` are calendar days and not moments, and an
issue description is free text that may say anything a date looks like.
