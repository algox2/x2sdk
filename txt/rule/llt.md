## llt: Rules
<a href="#llt-rules"></a>

llt journals, stores, prices and continues the model calls of a host as a
tree of segments.  Its rules are `dev.llrule` rows (`llrule llt`) and the
comments of `cpp/llt/`; the segment store is
[lib_prefix](/txt/rule/lib_prefix.md), and the usage is in
[/txt/exe/llt/README.md](/txt/exe/llt/README.md).  What follows is the design
that the source does not state, and the cost of each action.

### Decisions
<a href="#decisions"></a>

**`+` copies, and a segment has one parent.**  The user decided on 2026-11-10
that `A+B` is a copy of B's messages onto parent A.  A `thinking` block's
`signature` binds the block to the model and to the system prompt, tools and
messages before it, and on newer models it holds the reasoning, encrypted.  A
copy puts the block after another prefix, so a model with preserved thinking
(Claude Opus 5.5, Fable 5.1 and later) drops the block or answers 400 when a
turn replays it.  So every context is one chain, and the log is a tree.

**HEAD lives per worktree and attaches to the session.**  One HEAD for every
worktree and session would name no chain, so each worktree keeps its own HEAD
in `<git dir>/llt/HEAD`.  The prompt hook attaches it to `cc/<session>`,
because the proxy moves that ref and nothing else moves HEAD while a person
works in Claude Code.  The user named the action `-attach` on 2026-11-10,
since the worktree's files stay as they are.

**A turn reaches a session only when named.**  `gli -mrprep` asked haiku a
question with a bare `llt -eval`, in a worktree whose HEAD the prompt hook had
attached to the running session: the call sent the whole session to haiku
without the session's settings, and the API answered 400.  Had it succeeded, it
would have moved `cc/<session>`, the ref `-fork` reads.  A tool that calls
`llt -eval` sees neither the hook nor the session.  So a turn with no
expression, `-ref` or `-fork` on such a HEAD fails with `llt.session`, a
`-ref` naming a session's ref fails the same way, a turn moves `-ref` when
given and HEAD only otherwise, and no turn moves a `cc/` ref.  A caller that
wants a fresh question passes `nil` and a ref of its own.  The user decided on
2026-11-18 that the bare turn fails, so a person who meant the session learns to
add `-fork`.

**Side calls get refs of their own.**  Claude Code sends side calls (a job's
state, a prompt suggestion, a recap, a subagent's turn) under the session's
id.  One of them on `cc/<session>` would leave `-log`, `-tasks` and `-list` on
a one-message chain.  The user decided on 2026-11-10 that a list of filters,
`lltdb.sidecall`, finds side calls, and that `-list` shows them under refs of
their own.

**`nil` is the empty chain.**  The user decided on 2026-11-10 to add it, so a
turn on `nil` starts a chain with no system prompt or tools from any
worktree, and a pick onto nil copies a goal alone.  A ref that holds the zero
id is an unborn branch: a turn on it starts a chain and moves the ref.

**The time of a segment is the mtime of its file.**  It is the one time that
every segment has, from `-eval`, `-proxy` and `-import` alike, and it costs
one `stat` per row.  The id hashes the content, so a time inside the segment
would change its id, and the eval log holds no row for an imported segment.

**A row of `-log`, `-dump`, `-evallog` or `-eval` shows a short id.**  A
chain of `ref~N` names repeats one ref on every row and says less than an id;
the user decided this on 2026-11-10.  `-name` alone prints names.

**Old segments with several parents stay.**  The `-join` of an older llt
wrote such segments into `~/llt`, and the user chose not to migrate them.
They read by their first parent.

**A snapshot is taken as the prompt is submitted.**  The user decided this on
2026-11-10, so the tree is the one the user saw and the conversation ends
where the prompt's turn begins.  The proxy finds the main chain by its
content: a subagent, a suggestion or a title call never ends in the user's
prompt.

**The proxy reaches sessions through `~/.claude/settings.json`.**  The Claude
Code daemon builds the environment of each session it starts and drops
`ANTHROPIC_BASE_URL`, so a proxy named only in the environment of the process
that starts the daemon misses every session the daemon starts.  The `env` key
of the settings file reaches every session.  `-install -proxy` splices two
lines into a file that the user and Claude Code keep editing, and moves the
value it replaces to `ANTHROPIC_BASE_URL_orig`.  The user chose this over a
backup copy on 2026-11-07, because restoring a copy reverts every later edit.

**A request's dollars are exact or absent.**  A harness that picks the
cheapest model for each task reads these figures, so a cost off by a guessed
rate is worse than a cost left out.  A rule that picks between rows by order
or by how specific they are is refused, because `acr` keeps a table sorted by
key and that order means nothing.  The one value that no table states is the
TTL of a cache write whose usage omits it, which `-untimed_ttl` gives.

**The tables are compiled into `llt`.**  The binary carries the prices of
the tree it was built from, and runs from any directory with no file to find.

**Garbage collection keeps what a registered root reaches.**  This is decided
and not built.  A collection marks each segment that a registered root
reaches through parents.  It removes an unmarked segment only when the segment
is older than a grace age, because a run writes a segment before it moves the
ref to it.  A HEAD lives in a git dir that the repo does not list, so a root
reaches the collector only by registration.

### Waits and costs of -proxy
<a href="#waits-and-costs-of-proxy"></a>

`-proxy` and `-replay` run the main loop until the process is killed; every
other action reads files and exits.

A connection waits on its call alone.  The call ends in the done hook, which
puts the connection back on `cd_conn_io`.

A call costs two parses of its request, one serialization and one hash of
each message, one file test per prefix tried, and three small file writes:
the segment, its index entry and the ref.  The walk from the longest prefix
usually stops at the first or second try.  A day of about 2,800 calls and
2 GB of journal imports in about 40 seconds, so a call holds the loop for
about 14 ms, and its client receives the final chunk about 14 ms later.  The
journal prune removes a day folder of about two thousand files once a day,
and blocks the loop for a moment.  An eval log trim delays the one call whose
append found the log above `evallog_mb`.

- A call keeps its whole response in memory until the journal file is
  written, so memory grows with the largest response in flight, a few
  megabytes.
- A call of a session with a pending snapshot reads its segment again to
  match the prompt, O(messages of the call).
- `FSession.req_head` and `req_fields` hold one row per session the proxy saw,
  a few kilobytes each, kept until the proxy exits.

### Costs of -analyze
<a href="#costs-of-analyze"></a>

- Each session costs a read of the tail of its transcript for its name, and
  each journal file a read of its first 64 KiB.

### Cost of the other actions
<a href="#cost-of-the-other-actions"></a>

| table                         | action  | holds                                  | reftype | operations |
| ----------------------------- | ------- | -------------------------------------- | ------- | ---------- |
| `FDb.import`                  | -import | every journal file found               | `Lary`  | alloc: O(1) amortized |
| `FDb.bh_import`               | -import | files not yet read, by path            | `Bheap` | insert, pop: O(log n) |
| `FDb.logseg`                  | -log    | every segment the walk reached         | `Lary`  | alloc: O(1) amortized |
| `FDb.ind_logseg`              | -log    | reached segments by id                 | `Thash` | find, insert: O(1) |
| `FDb.bh_logseg`               | -log    | reached segments not printed           | `Bheap` | insert, pop: O(log n) |
| `FDb.graph`                   | -log    | the columns of the drawing             | `Val`   | per row: O(columns) |
| `FDb.evalcost`                | -log    | dollars per eval log segment           | `Lary`  | alloc: O(1) amortized |
| `FDb.ind_evalcost`            | -log    | priced segments by id                  | `Thash` | find, insert: O(1) |
| `FDb.listref`                 | -list   | the refs the time span kept            | `Lary`  | alloc: O(1) amortized |
| `FDb.bh_listref`              | -list   | kept refs not yet printed              | `Bheap` | insert, pop: O(log n) |
| `lib_prefix.FDb.shortkey`     | -list   | each name and its unique prefix length | `Lary`  | alloc: O(1) amortized |
| `lib_prefix.FDb.ind_shortkey` | -list   | the length of a name                   | `Thash` | find, insert: O(1) |
| `lib_prefix.FDb.bh_shortkey`  | -list   | names not yet given a length, sorted   | `Bheap` | insert, pop: O(log n) |
| `FDb.task`                    | -tasks  | the tasks the chain named, in order    | `Lary`  | alloc: O(1) amortized |
| `FDb.ind_task`                | -tasks  | the tasks by id                        | `Thash` | find, insert: O(1) |

- `-import` costs the proxy's cost per call plus the parse of the response,
  O(bytes) of journal.
- `-log` reads the eval log once, O(log size), at most `evallog_mb`.  A walk
  of n rows reads n segment files and stats n of them, O(n log n) for the
  heap, with one parsed segment in memory at a time.  The names of the rows
  cost one read of `index/parent`.  The drawing costs O(columns) per row,
  and the columns are at most one per expression.
- `-list` reads the last 256 KiB of each ref's transcript and up to 256
  segments of each chain.  The first short name sorts every ref component
  within its folder, O(n log n); the first short id of a segment folder reads
  and sorts that folder; each later lookup is O(1).
- `-tasks`, `-context` and `-show` of a range read two files per segment of
  the chain, O(turns), and keep the context in memory.
- `-name` builds its table on the first call after a ref write, O(segments
  the refs reach).
- `-set` costs O(steps + picks); `-dump` O(segments + refs);
  `-reindex` O(segments) reads, with the lines in memory; `-evallog`
  O(rows), with one row in memory.
- `-snapshot` runs git six times; the index copy and `add -A` cost O(files of
  the worktree), about 40 ms in this tree, which Claude Code waits for before
  it sends the prompt.

### Ideal final state
<a href="#ideal-final-state"></a>

Every call Claude Code makes on this host is journaled, one file per call,
the background jobs of the Claude Code daemon included.  Every report names
the sessions it covers.  A session also takes a snapshot after a pause of a
few minutes with no prompt, so the state a session ends in is kept even when
no next prompt comes.
