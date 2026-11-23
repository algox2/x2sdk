## llt - Large language tool
<a href="#llt"></a>
llt stores model calls as segments in a graph, the way git stores commits,
and runs new turns on them.  A segment holds the messages one call added and
names its parent, so a chain of segments is a whole conversation.  A ref names
the tip of a chain.  The repo lives in `~/llt`, which the `.llt` of a checkout
links to, and every Claude Code session on the host writes to it.

| action                | what it does |
| --------------------- | ------------ |
| `-install`            | link `.llt` to `~/llt`; with `-proxy`, point Claude Code at the proxy |
| `-proxy`              | journal each Claude Code call and store it as a segment |
| `-list`, `-log`       | list the refs; walk a chain |
| `-show`, `-context`   | print a segment; print the request a chain makes |
| `-eval`, `-i`         | run a turn on a chain against the Anthropic API |
| `-run`                | carry out a tool's llp procedure with no Claude Code session |
| `-set`, `-attach`     | write a ref; attach HEAD to one |
| `-snapshot`           | commit the worktree at each prompt, bound to its turn |
| `-analyze`, `-status` | report what the sessions cost; print the status line |

- The cost reports read Claude Code's transcripts
  ([What a token costs](#what-a-token-costs)).
- `llt -install` makes `~/llt` and links the checkout's `.llt` to it.  Run it
  again to repair a `.llt` that links to no directory; every other command
  refuses such a link.  A worktree that `wt` makes gets the checkout's link.
- A model call reaches the proxy because `-install -proxy` points Claude Code
  at it ([Journaling every api call](#journaling-every-api-call)).
- An expression names a segment of the graph
  ([Revisions](#revisions), [Expressions](#expressions)).
- HEAD is each worktree's own ref, and the prompt hook attaches it to the
  session working there ([Evaluating a turn](#evaluating-a-turn)).
- The library `lib_prefix` holds the segment store
  ([/txt/lib/lib_prefix/README.md](/txt/lib/lib_prefix/README.md)).

### Syntax
<a href="#syntax"></a>
```usage
llt: Large language tool
Usage: llt [[-expr:]<string>] [options]
    OPTION        TYPE    DFLT         COMMENT
    [expr]...     string               Expression; -log takes several, as git log takes revisions
    -session      regx    "%"          Regx of session ids or names to select
    -dir          regx    "%"          Keep the sessions whose directory matches this regx
    -after        string               Keep the sessions, or -list's refs, active after this time
    -before       string               Keep the sessions, or -list's refs, active before this time
    -untimed_ttl  string  "1h"         Cache TTL to charge a write whose TTL the transcript lacks
    -port         int     -1           Port -proxy and -replay listen on; 0 = any free one; -1 = the repo's option
    -repo         string  ".llt"       Repo directory: journal, segments, refs; .llt is made a link to ~/llt
    -ref          string  ""           Ref -eval and -run continue and move; with -list, a regx of the refs to list
    -model        string  ""           Model -eval and -run ask; empty = the model of the repo's options
    -cred         string  "anthropic"  Credd credential whose key -eval and -run send
    -fork         string  ""           Session -eval and -run sign as, through -proxy: its key, betas and settings
    -list                              (action) List the refs, newest segment first
    -analyze                           (action) Report cost per worktree and per model, as ssim tuples
    -status                            (action) Print the claude code status line; its json arrives on stdin
    -replay       string  ""           Answer every request with the response this journal file holds
    -install                           Link .llt to ~/llt and make the repo; -proxy: point Claude Code at -port
    -proxy                             Serve -port and journal every api call, until killed; -install installs it
    -eval         string  ""           (action) Evaluate one user turn, or @file holding it, and print the reply
    -i                                 (action) Read turns from stdin, one per line, each continuing the last
    -run          string  ""           (action) Carry out the llp procedure of this command, with no session
    -answer       string  ""           With -run: take each model and user answer from this file of llt.run_answer
    -maxstep      int     100          With -run: the most requests one run answers
    -timeout      int     3600         With -run: seconds each step may take: a run of a command, a hook, an answer
    -log                               (action; the default) Print the segments the expressions reach, newest first
    -graph                             With -log: draw the graph of descent left of each row, as git log --graph
    -show                              (action) Print the segment the expression names, or each of a range, as JSON
    -context                           (action) Print the context of the expression as JSON: system, tools, messages
    -tasks                             (action) Print the task list the chain of the expression leaves
    -name                              (action) Print the symbolic name of the segment: the nearest ref, ~N steps up
    -set          string  ""           (action) Write the ref of this name to the one segment the expression names
    -dump                              (action) Print each segment and ref of the repo
    -evallog                           (action) Print the eval log: every turn, or those that moved a ref
    -import       string  ""           (action) Write segments and session refs of the journal files under this path
    -config                            (action) Print the repo's options, .llt/config, with each field's comment
    -e                                 With -config: edit the options in $EDITOR, vi when unset, then write them
    -n                                 Print full segment ids; without -n a row shows each id's short form
    -reindex                           (action) Write index/ again from the segments; the remedy for a bad index
    -snapshot                          (action) Commit the worktree a prompt hook names, pending its model call
    -f            enum    table        (output) Format of -list and -log: an aligned table, or ssim tuples (table|ssim)
    -attach                            (action) Attach HEAD to the ref the expression names, else detach it there
    -verbose      flag                 Verbosity level (0..255); alias -v; cumulative
    -debug        flag                 Debug level (0..255); alias -d; cumulative
    -trace        string  ""           Trace expression: log categories to enable, as category[:filter],...
    -help                              Print help and exit; alias -h
    -version                           Print version and exit
    -signature                         Show signatures and exit; alias -sig
```

### What a token costs
<a href="#what-a-token-costs"></a>

Claude Code charges by the token, and the rate depends on the model and on
which of four categories the token falls in.  A *fresh input* token is one the
model has not been shown before.  An *output* token is one it produced.  A
*cache read* is a token recovered from the prompt cache, charged at a fraction
of fresh input: a tenth on most models, and less on the newest.  A *cache write* is a token placed into that cache, charged at
more than fresh input, and charged again according to how long the entry is
held -- five minutes or an hour.

The rates are rows of the `lltdb` namespace, compiled into `llt`, and
every row is keyed by a field the api reports in a request's usage.  A price
change or a new model is an `acr -insert` and a rebuild:

| table              | keyed by                            | holds |
| ------------------ | ----------------------------------- | ----- |
| `lltdb.price`      | model, `usage.speed`, prompt length | five rates per million tokens |
| `lltdb.mult`       | a usage field and its value         | a factor on every token rate |
| `lltdb.tooluse`    | a count under `server_tool_use`     | dollars per use |
| `lltdb.modelalias` | another spelling of a model id      | the model it names |

- A model can charge more for a long prompt: Claude Haiku 5.5 charges five
  times as much once the prompt, cache reads and writes included, passes
  100,000 tokens.  Each `lltdb.price` row covers prompts of at least its
  `minprompt` tokens, and the row with the largest `minprompt` the prompt
  reaches applies.
- `lltdb.usagefld` names the usage fields that carry a factor, now
  `service_tier` and `inference_geo`, and the value to assume when a usage
  omits one.  The factors multiply.

```bash
acr lltdb.price:claude-haiku-5-5/% | ssimfilt -t
```

A request is priced only when every lookup finds its row.  A model, speed,
service tier or tool that no row names leaves the request's tokens counted and
its dollars out, and the report says which model with `priced:N`.  Borrowing
another row's rate would produce a confident figure that no reader could tell
was invented.

### Where the money went
<a href="#where-the-money-went"></a>

`llt -analyze` prints ssim tuples, one row per worktree per qualifier.
Pipe them through `ssimfilt -t` for a table:

```bash
$ llt -analyze | ssimfilt -t
STAT              N_REQUEST  INPUT  OUTPUT  CACHE_READ  CACHE_WRITE  USD_OUTPUT  USD_CACHE_READ  USD
.,main            171        319    162354  63693354    836888       4.0589      31.8467         44.2760
.,subagent        305        754    10916   27854309    654616       0.2729      13.9272         18.2952

MODEL          N_REQUEST  INPUT  OUTPUT  CACHE_READ  CACHE_WRITE  USD      PRICED
claude-opus-5  759        1621   293464  118152183   2264573      84.4172  Y
```

The row key is the worktree and the qualifier, comma-separated.  The worktree
is the directory the session ran in, named relative to the directory `llt`
runs in, so a sibling worktree reads `../mybranch` and the current one reads
`.`; a directory in another tree entirely is written with a tilde when that
comes out shorter.  The qualifier is `main` or `subagent`, which separates a
session's own spend from the spend of the agents it fanned out to.

The rows partition the spend.  No row contains another, so any subset of them
can be added up, and a total is an `awk` away:

```bash
llt -analyze | ssimfilt report.llt -f:usd | awk '{n+=$1} END {print n}'
```

The model rows are what keep the worktree rows honest.  A model with
`priced:N` had at least one request that no row priced.  Its `usd` sums the
priced requests alone, so it and every worktree row it touched read low; the
model row is where a reader learns that.

### Sessions, and choosing which to report on
<a href="#sessions-and-choosing-which-to-report-on"></a>

A session is one Claude Code conversation, named by the uuid Claude Code gives
it.  A person names it too: the session name is its last `customTitle`, which
`claude --name` and `/rename` set, else the last component of its working
directory.  Two records of a session can be on disk.  Its transcripts are
`~/.claude/projects/<directory>/<session>.jsonl`, plus one file per subagent in
`<session>/subagents/`.  Its journal is the files that `-proxy`
wrote for its calls, one per call in a folder per UTC day.  A session that
began before the proxy ran has calls only in its transcript, and the journal
holds side calls that no transcript records.

`-session` is a regx that keeps the sessions whose id or session name it
matches.  `-dir` keeps the ones that started in a directory its regx matches,
as an absolute path or as the name the report prints, so `-dir:.` is exactly
the directory llt runs in.  `-after` keeps the ones still running after that time, and `-before` keeps the
ones that started before it.  `-session` chooses what `-analyze` charges and
which refs `-list` prints; `-dir` serves `-analyze` alone.  llt refuses either
with any other action.  A revision names a chain: `llt cc/<session> -log`.  A session that moved to another worktree keeps
the directory it started in, and `-analyze` still charges each call to the
directory its transcript line names.  With none of them every session on the host is
selected, and `-analyze` charges the selection:

```bash
llt -analyze -dir:.                         # the sessions of this directory
llt -analyze -dir:%/wt/% -after:2026-11-07  # what ran in a worktree today
llt -analyze -session:c884df30%             # one session, by id
llt -analyze -session:harness               # the sessions named harness
```

`-analyze` charges each api call once.  The api returns a request id, which the
journal file records and the transcript line records as `requestId`, so a call
that both recorded is charged from the journal, whose cache durations are
exact, and charged to the directory and qualifier its transcript line names.  A
call only a transcript recorded is charged from the transcript.  A call only
the journal recorded is charged to its session's directory, as `main`.

### Why the transcript and not a collector
<a href="#why-the-transcript-and-not-a-collector"></a>

The transcript already holds every figure the report needs, including which
model served each request and how long each cache write was held.  A telemetry
collector would add a daemon, a configuration, and a latency risk to obtain
strictly less.

Two properties of the transcript are load-bearing, and both are invisible to
someone reading the file for the first time -- which is why an improvised
`jq` sum over it is not merely absent but wrong, and plausible.

A single api request occupies several transcript lines, and every one of them
repeats that request's usage in full.  Adding up the lines therefore counts
most requests several times over; on a measured session that overstated output
tokens by 2.7x.  The lines of one request share a request id, and counting each
id once is what makes the total correct.

A cache write is priced by how long it was held, and the duration varies within
a single session: a main session caches for an hour while its subagents cache
for five minutes.  On a measured session, charging one rate across both would
have overstated the bill by 26%.  Each request records its own durations, so
each is priced at the rate it actually earned.

### What the numbers leave out
<a href="#what-the-numbers-leave-out"></a>

Auxiliary model calls -- the small background traffic Claude Code makes on its
own behalf -- appear in no transcript, so a session with no journal leaves
them out.  They run around two parts in a thousand, so such a report reads
slightly *lower* than the cumulative `cost` on the status line, which does
include them.  The journal records them, so a session run through the proxy
includes them.

A cache write whose duration the transcript did not record is priced at the
duration `-untimed_ttl` names, an hour by default, which makes that report's
cache-write dollars an estimate. A current Claude Code times every cache write,
so this does not arise for a current transcript; when it does, `llt` says so
on stderr, naming the token count and the duration it assumed. Nothing else in
the report is estimated.

### Journaling every api call
<a href="#journaling-every-api-call"></a>

`llt -proxy` keeps a permanent journal of every api call Claude Code
makes, one json file per call.  Name its fixed port in Claude Code's
settings, then run it:

```bash
llt -install -proxy
llt -proxy
```

`-install -proxy` edits the settings and ends; it serves nothing.

Claude Code sends each call to `ANTHROPIC_BASE_URL`, which then names the
proxy on 127.0.0.1.  Each call goes on to the server of the model that its
body names ([The server of a model](#the-server-of-a-model)).  The response
comes back to Claude Code as it arrives, so a streamed answer is not delayed.

When a response ends, the proxy writes the call's file under the `journal`
folder of the repo, which `-repo` names and which is `.llt` by
default, as `<YYYY-MM-DD>/<HHMMSS.uuuuuu>-<model>.json`, named for the moment the request
arrived, in UTC.  The proxy removes the day folders older than the repo's
`journal_days` option, 7 by default, when it starts and on the first call of
each day; a folder whose name is no day stays.

| field                   | holds |
| ----------------------- | ----- |
| `send_time`, `end_time` | when the request arrived and the response ended |
| `model`, `status`       | the model that answered, and the http status |
| `usage`                 | token counts, the final ones of a streamed response |
| `charge`                | dollars by kind, priced from `lltdb`, and `priced` |
| `cache`                 | the TTL asked for, the expiry, and the next call's cost |
| `request`               | method, uri, headers and the body as sent |
| `response`              | headers, and the body as the server sent it |

- `cache.usd_next_read` is what the next call pays for this prompt while the
  cache entry lives, and `usd_next_write_5m` and `usd_next_write_1h` what it
  pays once the entry has expired, at `expire_time`.  `ttl` is `1h` when any
  breakpoint of the request asks for an hour.
- The `authorization`, `x-api-key` and `cookie` headers are left out.  Every
  file still holds a whole conversation and whatever secrets were read into it,
  so the directory is created readable by its owner alone.

```bash
jq '{model, usd: .charge.usd, ttl: .cache.ttl}' ~/llt/journal/*/*.json
```

A session that the Claude Code daemon runs, such as a background job or a
fleet session, starts with an environment of the daemon's making, which drops
`ANTHROPIC_BASE_URL`.  The settings file reaches those sessions too, so
`-install -proxy` writes the variable there.

`-install -proxy` sets `env.ANTHROPIC_BASE_URL` in `~/.claude/settings.json` to
`http://127.0.0.1:<-port>`, the `port` option by default, and every Claude Code session
started after that sends its calls to the proxy.  The run also adds the
prompt hook that takes [snapshots](#snapshots-of-a-worktree-at-each-prompt).
A value the variable held
before moves to `env.ANTHROPIC_BASE_URL_orig`, and a second `-install -proxy` leaves
that line alone.  Each run prints what to edit to undo it: set the variable
back to the `_orig` value and delete the `_orig` line, or delete the variable
when there was no `_orig`, and delete the `-snapshot` hook.  The run prints a server named before too.  For
`-proxy` to reach it, give each model that url in the repo's config.  `-proxy`
serves until it is killed, so keep it running in a terminal or a service of
its own.

Three costs come with it.  A session sends its calls to the proxy only once
it starts after `-install -proxy`, and while the proxy is down every such session
fails its calls.  Claude Code turns Remote Control off when
`ANTHROPIC_BASE_URL` names another server.  And a call in flight when the
proxy dies fails.

`llt -replay:<file>` serves on `-port` and answers every request with the
response the journal file holds.  It is a stand-in for the server, which is
how the tests drive `-proxy` and `-eval` without a network.

### The server of a model
<a href="#the-server-of-a-model"></a>

Each row of `lltdb.model` names a model and its `url`, the server that answers
calls to it.  Every model the tree lists has `https://api.anthropic.com`.  A
call goes to `<url>/v1/messages` of its model's server, and the model is the
one that the request body names.  `-eval` and `-i` ask the model `-model`
names, or, when `-model` is empty, the model of the repo's options
([The repo's options](#the-repo-s-options)), `claude-opus-5-5` by default.  `-proxy` reads the model of each call
that a client sends.

- A model of `lltdb.modelalias` goes to the server of the model it names.
- `-model` takes a model of `lltdb.model` or `lltdb.modelalias`, and llt
  refuses any other name with `llt.model`.
- `-proxy` sends a call whose model `lltdb.model` lacks to the server of
  `-model`.  The first such call of each model prints one `llt.model` line
  naming the model and the server.
- A call that names no model goes to the server of `-model`.

The repo's config may give a model another server, such as a local model
server or a test stand-in: one `lltdb.model` tuple per model, which replaces
the `url` of that model's row ([The repo's options](#the-repo-s-options)).

```bash
echo 'lltdb.model  model:claude-opus-5-5  url:http://127.0.0.1:9000' >> .llt/config
```

### Evaluating a turn
<a href="#evaluating-a-turn"></a>

`llt -eval` sends one user turn to the Messages API, prints the reply as
it streams in, then prints one `report.llt_eval` row.  The turn is the text itself, or the
contents of a file when it starts with `@`; `@@` stands for a literal `@`.

```bash
llt -eval:'Summarize the README in three lines' -model:claude-haiku-5-5
llt -eval:@question.txt abc5bc17
llt -ref:work -i
```

Each turn becomes a segment, a json file under `segment/` in the repo, named
by the SHA1 of its text.  The id's first two hex digits name a folder, as in
git's object store, so segment `abc5bc17…` is the file
`segment/ab/c5bc17….json`.  The file holds the segment's type, its parent,
the model that replied, and the turn's two messages:

```json
{"type":"turn","parents":["<parent id>"],
 "model":"claude-opus-5-5","messages":[{"role":"user",...},{"role":"assistant",...}]}
```

A segment of type `root` holds a system prompt and tools and no messages, and
has an empty `parents` list.  A segment of type `text` holds the text of a
file as one user message, with no model.  The type is part of the hashed
text.

A segment has at most one parent, so the segments form a tree.  The first
turn of an `-eval` chain has an empty `parents` list too.  The context of a
segment is the context of its parent, then its own messages, so a turn keeps
its parent's chain as a byte-identical prefix, and that prefix reads from the
prompt cache.  Two turns with the same parent are a fork, and both read the
shared prefix from the cache.

A ref is a name for a segment, a file under `ref/` in the repo that holds the
segment's id, as a git branch does.  A ref name is one or more path
components separated by `/`, such as `cc/<session>`.  Each component is
non-empty, starts with no dot and holds no `^`, `~`, `+` or `%`, and the name
starts with no `@`, because an expression reads these characters.  No ref is
named `nil`, because an expression reads `nil` as the empty chain.

#### Revisions
<a href="#revisions"></a>

A revision names a segment, as in git.  It starts with a ref name, a full
segment id or a unique prefix of an id; a ref of that name wins.  A name
that holds `%` is a pattern, as `-list` prints a short name: each component
that ends in `%` matches a component that starts with the text before the
`%`, and each other component matches itself.  The pattern names the one ref
it matches, else the one segment whose id starts with the digits before a
lone `%`.  A pattern that two refs match ends the run with a message that
lists them.  Suffixes then step back through parents, and they compose:

| revision       | names |
| -------------- | ----- |
| `demo`         | the segment ref `demo` holds |
| `abc5bc17`     | the one segment whose id starts with these digits |
| `abc5bc17%`    | the same segment, as `-list` prints its id |
| `cc/b996af8c%` | the one ref this pattern matches |
| `demo^`        | the parent of `demo` |
| `demo^0`       | `demo` itself |
| `demo~3`       | three steps back along parents |

A step to a parent that does not exist ends the run with a message that
names the revision, and so does `^N` with N above 1.

#### Expressions
<a href="#expressions"></a>

llt's positional argument is an expression, which names one segment.  An
expression is one or more operands joined by `+`, and `A+B` is a cherry-pick:
a copy of B's messages whose parent is A.

```
expr    = operand ('+' operand)*
operand = revision | A..B | ..B | @file | nil
```

| operand    | names |
| ---------- | ----- |
| `main~2`   | the one segment a revision names |
| `A..B`     | each segment of the range, oldest first |
| `@goal.md` | a `text` segment that holds the file's text |
| `nil`      | the empty chain, whose id is forty zeros |

- The copy holds B's type and fields, its parent A, and the field `from`,
  which holds B's id.  The context of `A+B` is A's context, then B's
  messages.
- `+` reads left to right, so `A+B+C` is `(A+B)+C`.  A range operand picks
  each of its segments in turn, oldest first, as `git rebase --onto` does, so
  `A+x..b` copies the turns after x up to b onto A.
- The first operand is the start, so a range there ends the run.  A root
  holds no messages, so picking one ends the run too.
- A copy is named by its content, as every segment is, so one pick always
  gets one id.  `-eval`, `-i` and `-set` store the copies an expression makes.
  `-log`, `-show`, `-context` and `-name` build them in memory and leave the
  repo as it was; such a copy has no file, so its time is the time of the run.
  `@file` follows the same rule.  A file path holds no `+`.
- `nil` is the empty chain, the identity of `+`.  `nil+B` is a copy of B's
  messages with no parent, whose `from` holds B's id; `A+nil` is A, and
  `nil+nil` is nil.  As an end of a range, nil is the empty chain, so
  `nil..B` is `..B`.  Nil has no parent, so `nil^` ends the run.
- The id of nil is forty zeros, and it names nil as the word does.  No
  segment file holds it, so an id prefix of zeros never matches it, and a
  segment with no parent stores an empty `parents` list.
- `-log` takes several expressions, as `git log` takes several revisions;
  every other action takes one.

A turn with no expression continues the segment that ref `-ref` holds, or
else the segment HEAD holds, or starts a new chain when there is neither.  A
turn on `nil` starts a new chain with no system prompt and no tools.
`-ref` names the ref a run continues when the expression is empty, and moves
the ref to each new segment; for a turn `-ref` is one ref name, because it is
the name that moves.  A turn moves `-ref` when the run names one, else HEAD.  `-list` reads `-ref` as a SQL regx of the refs to list.

HEAD is the ref of the git worktree llt runs in: each worktree keeps its own,
in `<git dir>/llt/HEAD`, and every turn of `-eval` and `-i` without `-ref`
moves it, or moves the ref HEAD is attached to; a fork and `-run` leave it.  So a run of `llt
-eval:<text>` builds one chain per worktree, and `-log`, `-show` and
`-context` with no expression act on the ref `-ref` names when it exists, or
else on HEAD.  Outside git there is no HEAD.

`llt -attach <ref>` attaches HEAD to a ref, as `git switch` does: the HEAD
file holds `ref: <ref>`, HEAD holds what the ref holds, and a turn on HEAD
moves the ref.  `llt -attach <expr>` with an expression that names no ref
detaches HEAD at the expression's segment.  The prompt hook attaches HEAD to
`cc/<session>` at each prompt
([Snapshots of a worktree at each prompt](#snapshots-of-a-worktree-at-each-prompt)),
so a bare `llt` logs the session that last took a prompt in the worktree.

```bash
llt -attach main
llt -attach cc/b3ff4ddd%
llt -attach main~2
```

- A pattern with `%` attaches to the one ref it matches, as `-list` prints
  its name.
- An attached HEAD names no segment in `-log`; the ref it is attached to does.
- Two sessions in one worktree pass HEAD between them at each prompt.
- A turn reaches a session's chain only when the run names it, with
  `-fork:<session>` or an expression such as `cc/<session>`, and moves no
  `cc/` ref, since only `-proxy` moves one: a turn with no expression, `-ref`
  or `-fork` on a HEAD attached to `cc/<session>`, or a `-ref` that names a
  session's ref, fails with `llt.session` before it sends a request, and a
  turn on an expression leaves such a HEAD as it is.
- `-attach` prints the `report.llt_ref` row of the ref, or of HEAD when it
  is detached.

```bash
llt main -eval:'Start from main'
llt -eval:'Go on'
llt nil -eval:'hi'
llt -log
llt main+task -eval:'Summarize the result' -ref:main
llt A+x..b -context
```

`llt -set:<name> <expr>` writes ref `<name>` to the segment the expression
names, HEAD when it is empty, and prints a `report.llt_ref` row.  A ref
that holds nil is an unborn branch, as `git switch --orphan` makes one: a turn
with `-ref` on it starts a new chain and moves the ref to the turn's segment,
and `-log` and `-show` of it print nothing.  A goal is a file stored as a text
segment under a ref, and a turn picks it onto a chain, or onto nil to start a
chain with the goal alone:

```bash
llt -set:goal/x @goal.md
llt root+goal/x -eval:start
llt nil+goal/x -eval:start
llt -set:side nil
llt -ref:side -eval:'Start a side chain'
```

`-i` reads turns from stdin, one per line, after the `-eval` turn when there
is one.  The first turn's parent is the segment the expression names.  Each
later turn's parent is the segment the turn before it wrote.  A turn that
fails leaves the parent of the next turn as it was.  The run ends with the
input.  On a terminal a line editor with history reads the lines.

The row gives the new segment's id, which the next turn passes as its
revision; its parent; the expression as typed, empty for a turn that
continues the one before it; the model, why the reply ended, the four token
counts and the price.  A failed call writes no segment, prints the server's
answer, and exits 1.

- The key is the credential that `-cred` names, `anthropic` by default, which
  credd holds.  It travels in the request header and stays out of the journal.
- Every call is journaled like a call the proxy carries.
- The request asks the API to cache the prompt for five minutes.  A fork made
  after that writes the prefix again.
- A chain whose root holds a system prompt and tools, as the root of a Claude
  Code session does, sends them, so `llt -eval:<text> cc/<session>` continues that
  session.
- A segment that an older llt wrote with several parents reads as a segment
  of its first parent; the further parents are ignored.

### The refs
<a href="#the-refs"></a>

A ref names the tip of a line of work, as a git branch does: `cc/<session>`
for each journaled Claude Code session, a ref per kind of side call
([Side calls](#side-calls)), `snap/<session>` for its last snapshot, and each
name `-set` wrote.  These live in the repo; HEAD lives in each worktree, and
`-list` leaves it out.  `llt -list` prints one `report.llt_ref` row per ref, the
ref whose segment llt stored last first, and the lesser name first when two
times tie.  It prints the rows as an aligned table, with `-` in an empty cell;
`-f:ssim` prints them as ssim tuples.

| field     | holds |
| --------- | ----- |
| `ref`     | the short name of the ref |
| `segment` | the short id of the segment the ref holds |
| `session` | the session name of the session the ref names |
| `time`    | the time llt stored the segment, cut to 0.1 s |
| `user`    | the first line of the text a person typed last on the chain |
| `reply`   | the first line of the segment's reply, or its tool calls |

- The short name cuts each component to its shortest prefix of at least 8
  characters that no other name in its folder starts with, and appends `%`
  when that is shorter.
  So `agent/5422d8e8-<rest>/a7d1265db94e7f843` prints as
  `agent/5422d8e8%/a7d1265d%`, and the short name names the ref in any
  expression ([Revisions](#revisions)).
- The short id is the shortest prefix of the id, at least 8 characters, that
  no other segment's id starts with, and a `%`.  A ref that holds nil shows
  `nil`.
- llt reads the session name from the last 256 KiB of the transcript.
- The user text passes by the text Claude Code adds to a user message, which
  the rows of `lltdb.inject` match, and walks back along the chain up to 256
  segments to find it.
- `-ref`, read as a SQL regx, keeps the refs whose name it matches.
- `-session` keeps the refs of the sessions whose id or session name it
  matches; a ref that names no session, such as `main`, then drops out.
  `-after` and `-before` keep the refs whose segment llt stored in that span.

```bash
llt -list | head
llt -list -session:harness
llt -list -ref:recap/%
llt -list -after:2026-11-10 -f:ssim
```

- A ref that holds nil, an unborn branch, prints the zero time and no text.

### Names of segments
<a href="#names-of-segments"></a>

A row that `-log`, `-dump`, `-evallog` or `-eval` prints shows each segment
by its short id, the shortest prefix of at least 8 hex digits that no other
segment's id starts with, and a `%`, as `git log --oneline` abbreviates a
commit.  The short id is a revision, so it reads back to the same segment.
`-n` prints full ids.

`llt <rev> -name` prints the symbolic name of one segment, the way `git
name-rev` does: `demo` for the segment ref demo holds, `demo~2` for the one
two parent steps below it.  The nearest ref wins, then a detached HEAD, then
the lesser ref name.  A segment that no ref reaches keeps its id.  The name of
nil is `nil`.

```bash
llt -log
llt ca2b99543b% -name
llt cc/<session> -log -n
```

- An attached HEAD names no segment; the ref it is attached to does.
- The eval log stores full ids; `-evallog` cuts them as it prints.

### The log
<a href="#the-log"></a>

`llt <expr>` with no action prints the log of an expression, as `git log`
does; it is short for `llt <expr> -log`.  A bare `llt` prints the log of
HEAD, or of the ref `-ref` names when that ref exists.  With the prompt hook
installed, HEAD is attached to the session that last took a prompt in the
worktree, so a bare `llt` logs that session.  The log of one
expression lists the segments that `-context` of it uses: the segment the
expression names and its chain to the root, one `report.llt_log` row each.
Several expressions list the chains of all of them, each segment once.  Nil
reaches no segment, so `llt nil` prints no row.

`-log` prints its `report.llt_log` rows as an aligned table, with `-` in an
empty cell, and `-f:ssim` prints them as ssim tuples.  A row gives the
segment's short id, its parent, the segment it was picked from when it is a
copy, the model, its cost in dollars, and one `text` cell.  The cost is the sum
of the `usd` of every eval log row that wrote the segment, so a turn that
`-proxy` or `-eval` stored shows what its api call cost.  A copy, an imported
segment, or a segment whose rows the `evallog_mb` cut removed shows `-`.  The
`text` cell holds the first line a person typed in the segment after `> `, then
` -> ` and the reply, each part only when the segment has it, cut to 100 bytes.
A reply with no text shows its tool calls as Claude Code shows them, such as
`Bash(Show working tree status)`: the tool's name and its description, or else
its command, file path, pattern, url, query or prompt.  So `llt main+goal/x`
lists the copy of the goal first, then main's chain.

- Text that Claude Code adds to a user message does not count as typed.  A
  row of `lltdb.inject` matches the first line of such a text block.  A row
  with `wrap:Y` matches the line that Claude Code puts before a message the
  user sent mid-turn, and the text after that line counts as typed.

The rows come newest first, in the order of the time llt stored each segment,
which is the mtime of the segment's file.  llt writes a segment once and never
rewrites it, and writes a parent before its child, so a child never sorts
below its parent unless both share one time.  Two segments with one time
print in the order of their ids.  A copy of the repo that drops mtimes, such
as `cp` without `-p`, reorders the log.

`-graph` draws the tree left of each row, as `git log --graph` does: one
column per line of descent, `*` for the row's own segment, and `|` and `/` for
the lines that link a segment to its parent.  The drawing is padded to its
widest line, so the table stays aligned.  Two chains of a fork meet at their
fork point:

```
      SEGMENT    PARENT     FROM       MODEL            USD     TEXT
*     87603571%  dac44a80%  -          claude-opus-5-5  0.0002  > four -> Hello, "world".
| *   09a9d958%  4bf77983%  -          claude-opus-5-5  0.0002  > five -> Hello, "world".
* |   eabe3199%  4bf77983%  -          claude-opus-5-5  0.0002  > two -> Hello, "world".
|/
*     4bf77983%  -          -          claude-opus-5-5  0.0002  > one -> Hello, "world".
```

```bash
llt
llt main -n
llt main side -graph
llt main~2 | ssimfilt -t
```

### One segment
<a href="#one-segment"></a>

`llt -show <expr>` prints the JSON of the segment that an expression names,
one key per line.  The output parses as JSON, so `jq` reads it.  A copy that
the expression makes prints as its file would hold it.  `llt -show nil` prints
nothing.

`-show` also takes a range, and prints each segment of it, oldest first.
`A..B` is the segments of B's chain that are not on A's: the turns after A
when A is an ancestor of B, and B's turns after the fork point when A and B
forked.  `..B` is B's whole chain, root first.

```bash
llt -show main
llt -show main^ | jq -r '.messages[1].content[0].text'
llt -show main+goal/x | jq -c '[.parents, .from]'
llt -show main~3..main | jq -c '.messages[].role'
llt -show cc/<session1>..cc/<session2> | jq -r .type
```

### The context of a segment
<a href="#the-context-of-a-segment"></a>

`llt -context <expr>` prints the context of the segment that an expression
names, as one JSON object, one key per line: the root's `system` and `tools`,
then `messages`, the turns of the segment's chain from the root on.  The
object is the request body a turn on the expression sends, less the model,
the limits and the new turn.  It calls no model and leaves the repo as it was,
so it shows what an expression sends before a turn pays for it.  The context
of nil is `{"messages":[]}`.

```bash
llt -context main | jq '.messages | length'
llt -context main^ | jq -r '.messages[-1].content[0].text'
llt -context main+goal/x | jq -r '.messages[-1].content[0].text'
llt A+x..b -context
```

### The task list of a chain
<a href="#the-task-list-of-a-chain"></a>

A model plans with the task tools of its harness: `TaskCreate` adds a task,
and `TaskUpdate` changes the status, subject, owner or blockers of one.  The
calls and their results are messages of the chain, so `llt <expr> -tasks`
replays them and prints the task list as the chain left it at that segment.
It prints one `report.llt_task` row per task, in the order the chain first
named the tasks, with its id, status, owner, blockers and subject.  It calls
no model and leaves the repo as it was.

```bash
llt cc/<session> -tasks
llt cc/<session>~10 -tasks
```

- A call counts only when the next message holds its `tool_result` and the
  result is no error.  The model learns what the harness did from the result
  alone, so a call that the user interrupted or refused changed nothing.
- The harness gives a task its id, and only the result names it: `Task #12
  created successfully: <subject>`.  The new values of an update come from
  its input.
- A deleted task prints no row.  An update of a task the chain never created,
  as after a compaction, makes a row that holds only what the update set.
- Claude Code keeps a session's list in `~/.claude/tasks/<session>/`, one
  file per task, and deletes the files once every task is completed.
  `-tasks` keeps the completed tasks, since the chain did complete them.

### Every segment and ref of the repo
<a href="#every-segment-and-ref-of-the-repo"></a>

`llt -dump` prints one `report.llt_segment` row per segment of the repo, with
its id, type, parent, the segment a copy was picked from, and model.  It then prints one
`report.llt_ref` row per ref, as `-list` prints it
([The refs](#the-refs)).  The rows come in the order the folders list them;
pipe them to `sort` for a stable order.

```bash
llt -dump | sort
llt -dump | grep report.llt_ref
```

### The eval log
<a href="#the-eval-log"></a>

Every turn that `-eval`, `-i` or `-proxy` evaluates appends its
`report.llt_eval` row to the repo's eval log, `<repo>/evallog`, with three
more fields: the time, `dir`, the worktree that ran it (empty for a proxied
call), and `ref`, the refs the turn moved.  `-import` writes no rows, because
it rebuilds segments and adds no evaluation.  `llt -evallog` prints every row,
oldest first; `llt <ref> -evallog` prints the rows that moved the ref, and for
HEAD only this worktree's rows.

```bash
llt HEAD -evallog
llt cc/<session> -evallog | ssimfilt -t
```

- Concurrent appenders write whole lines: each append holds a lock on the
  file.
- When an append leaves the log above `evallog_mb` (10 MB by default; 0 keeps
  every row), it keeps the newest half of the lines.

### Indexes
<a href="#indexes"></a>

The folder `<repo>/index/` holds files that llt derives from the segments, one
file per index, so a walk finds a fact without reading each segment's JSON.
`index/parent` gives each segment's parent, one line per segment: the
segment's id, then a space and the parent's id when the segment has a parent.
A root and a text segment have a line of one id.  `index/snapshot` gives the
snapshot of a conversation's segment, one line per snapshot: the segment,
then a space and the snapshot's id
([Snapshots](#snapshots-of-a-worktree-at-each-prompt)).

```
e70327914627d28658971aa13cebc6c0ce4db802 34fdfed70a25b1ec0a2054e7a9cd31b0c62bb980
9a324618400e6a14891a5376a4583a641f8f2296
```

Names, revision steps (`^`, `~N`), ranges and `-context` take parents from
it.  `llt -reindex` writes both indexes again from the segments.

```bash
llt -reindex
```

- Each segment that llt writes appends its line, under a lock on the file.
  A line that appears twice is harmless, because both copies hold the same
  text.
- A lookup of a segment the index lacks reads the segment and appends its
  line, so a repo with no index builds one as walks reach its segments.
- The segments are the truth: when the index and a segment disagree, the
  segment is right, and `-reindex` is the remedy.

### Claude Code sessions as segments
<a href="#claude-code-sessions-as-segments"></a>

`-proxy` writes each Claude Code call it carries as a segment, beside its
journal file, and moves the ref of the call to it: `cc/<session>` for a main
call ([Side calls](#side-calls)).  The session is the
call's `X-Claude-Code-Session-Id` header.  `llt -import:<path>` does the
same for journal files already written: one file, a day folder, or the whole
journal folder, in the order of the file names, which is the order of the
calls.  It prints one `report.llt_import` row of counts.

```bash
llt -import:~/llt/journal/2026-11-09
llt -log cc/<session>
llt -eval:'What did we decide?' cc/<session>
```

A call's request repeats the whole conversation, and the segment keeps only
what is new:

1. Normalize the request: a `system` prompt, a message content or a
   `tool_result` content given as a string becomes a list that holds one text
   block with that text, as the API reads it.  Each `cache_control` field of a
   block or a tool goes, because Claude Code moves these markers from call to
   call.  `-eval` stores its turns in the same form.
2. Write the root, a segment of type `root` that holds the request's
   `system` and `tools`.  Sessions that share a system prompt and
   tools share one root file.
3. Find the parent: the stored segment whose context is the longest prefix of
   the call's messages under that root.
4. Write the segment: the messages past that prefix, then the reply, rebuilt
   from the stream as `-eval` rebuilds it, with each field of each block kept in
   the order the server sent it.
5. Move the call's ref to the segment.

The repo's `prefix/` folder is the index the parent is found by.  Each
segment has an entry there, named by the SHA1 chain of its context: the root
id, then each message in turn.  The entry holds the segment's id, so a call
finds its parent with one hash per message and one file test per prefix it
tries, longest first.

| `report.llt_import` | counts |
| ------------------- | ------ |
| `ncall`             | calls written as a segment |
| `nskip`             | calls of another path or status, or whose reply does not parse |
| `nfail`             | calls whose segment, index entry or ref was not written |
| `nfork`             | written calls whose parent is not the segment their session ref held |

- Only a `POST` to `/v1/messages` with status 200 and a whole reply becomes a
  segment.  `count_tokens` calls and errors pass over.
- A segment file that exists already holds the same text, so writing a call
  twice changes nothing but the ref.
- Claude Code rewrites earlier messages: it compacts, clears old tool
  results, and sends one message as a string on one call and as a text block
  on the next.  A rewritten message makes the prefix shorter, and the segment
  forks there.

#### Side calls
<a href="#side-calls"></a>

Beside the turns of a conversation, Claude Code makes side calls under the
session's id: it summarizes a background job's state, suggests the next
prompt, writes a recap, and runs subagents.  A side call that moved
`cc/<session>` would leave the session's chain on a one-message call.  So
each row of `lltdb.sidecall` names a kind of side call, and a call that a
row matches moves `<sidecall>/<session>` instead.  A call no row matches is
a main call, and moves `cc/<session>`.

| field    | matches |
| -------- | ------- |
| `header` | a request header the call carries; empty matches every call |
| `system` | an sql regx of the system text, its blocks joined by newlines |
| `user`   | an sql regx of the first text block of the last message |

```
inline-command: acr lltdb.sidecall | ssimfilt -t
SIDECALL  HEADER                  SYSTEM                                   USER                                       COMMENT
activity                          %                                        Describe your most recent action in %      The few words that name what a subagent does now
agent     x-claude-code-agent-id  %                                        %                                          A subagent's call; its ref ends with the agent id
jobstate                          %A user kicked off a Claude Code agent%  %                                          The summary of a background job's state
quota                             %                                        quota                                      A one-token probe of the account's quota
recap                             %                                        The user stepped away and is coming back%  The recap of the session for a user who returns
suggest                           %                                        \[SUGGESTION MODE:%                        The suggestion of the user's next prompt

N_SELECT  N_INSERT  N_DELETE  N_IGNORE  N_UPDATE  N_FILE_MOD  N_BADLINE
6         0         0         0         0         0           0

```

- The first row in name order that matches wins.
- A row that names a header adds the header's value to the ref, so each
  subagent has its own chain under `agent/<session>/<agent id>`.
- `-import` reads the same table, so importing the journal again moves each
  ref where the proxy now would.
- A new kind of side call is a new row; a ref that `-list` shows with an
  odd user text points at one.

### Forking a live session
<a href="#forking-a-live-session"></a>

`-eval -fork:<session>` asks a question of a Claude Code session that runs
through `-proxy`, and leaves the session alone.  The turn continues `cc/<session>`
when no expression names another parent.  It goes out with the session's own
key, betas, model, and thinking, effort and context settings.  So the fork
reads the session's prompt from the cache, at a tenth of the input price or
less, and a tool that the session runs can ask what the session knows.

```bash
llt -eval:'Does the branch file list a deferral? Answer yes or no.' -fork:$CLAUDE_CODE_SESSION_ID
```

- The proxy keeps each session's newest main call in memory, key included, and
  answers `GET /llt/fork/<session>` with it.  Only a client that shows the
  repo's `secret` file, which the proxy writes readable by the user alone,
  gets the answer.  The key never reaches a file.
- A parent that ends in tool calls, as a session does while a tool runs, gets
  each call answered "still running" before the question.
- The fork moves `-ref` alone.  HEAD stays where it is, because the prompt
  hook attaches it to the session's own ref.
- A session that the repo holds no `cc/<session>` ref of ends the fork with
  `llt.fork`, unless an expression names the parent.
- A proxy started after the session's last call holds nothing for it; the fork
  fails with 404 until the session sends one more prompt.

### Carrying out an llp procedure with no session
<a href="#carrying-out-an-llp-procedure-with-no-session"></a>

A tool that speaks llp prints a request at each step only a model session
takes, and exits ([/txt/protocol/llp/README.md](/txt/protocol/llp/README.md)).
`llt -run:<command>` takes the session's place in a terminal, cron or a CI job.
llt runs the command, answers its request, and runs the request's continuation
with the answer on stdin.  It repeats until a run prints no request, a
continuation is empty, or a step fails.

```bash
llt -run:'gli -squash -llp'
```

| request      | `llt -run` answers with |
| ------------ | ----------------------- |
| `llp.tell`   | the text, printed |
| `llp.aieval` | a turn on the run's chain |
| `llp.agent`  | `claude -p` with the brief, in the run's directory |
| `llp.ask`    | the line the user types at the terminal |
| `llp.invoke` | the hook Claude Code runs for the tool |

- Every aieval of one run continues one chain, so a later judgment reads the
  earlier questions and answers.  The chain is `-ref`, else
  `run/<seconds>-<pid>`, and starts empty.  An expression names its first
  parent, and `-fork:<session>` starts it in a fork of the session's context
  ([Forking a live session](#forking-a-live-session)).  The run leaves HEAD
  where it is.
- The chain holds no tools, so an aieval gets a judgment in words.  A reply
  that stops for a tool call, as a fork's may, fails the step with
  `llt.run_tooluse`: a step that needs tools asks with `llp.agent`.
- `claude -p` runs under the checkout's `.claude/settings.json`, and refuses a
  call those settings leave to the user's approval, so an agent gains no
  permission the user did not grant.  Its report on stdout is the answer.
- `EnterWorktree name:<name>` runs the settings' `WorktreeCreate` hook with the
  JSON Claude Code sends, and moves the run into the directory the hook's last
  line names.  `ExitWorktree action:keep` moves the run back to the directory
  it started in; `action:remove` runs the `WorktreeRemove` hook first.  The
  answer is the directory.  `SendMessage` reaches no session, and fails the
  step with `llt.run_tool`.
- `llp.ask` reads one line at the terminal, `/dev/tty`.  A run with none, as
  under cron, fails the step with `llt.run_noterminal`.
- The answer to a request with a `schema` is JSON that follows it: its `type`,
  `required`, `properties`, `items` and `enum`.  llt drops a fence of ```
  lines around the JSON, and an answer of another shape fails the step with
  `llt.run_schema`.
- An answer that holds the value of the variable a `dev.cred` row names, or the
  key llt sends, fails the step with `llt.run_secret`.  No continuation reads
  it.
- llt prints each line of a run that does not begin with `llp.` as it arrives,
  the text of each `llp.tell`, and an `llt.run_step` row per request it
  answers.  A `report.llt_run` row ends the run: the requests answered, the
  exit code, the chain and the cost of the model calls.  The exit code is that
  of the last run of a command, or 1 when a step failed.

### Snapshots of a worktree at each prompt
<a href="#snapshots-of-a-worktree-at-each-prompt"></a>

A snapshot pairs the files of a worktree with the conversation at the moment
the user submits a prompt.  A new worktree made from the snapshot's commit,
with a turn on the snapshot's segment, starts from the same state, so a
prompt can run again with another model, another wording or another tool.

`-install -proxy` adds a `UserPromptSubmit` hook to `~/.claude/settings.json` that
runs `<llt> -snapshot -repo:<repo>`, both by full path.  A run that names another
llt or repo rewrites that hook, so the file keeps one.  Claude Code runs it as
each prompt is submitted and hands it a json object on stdin.

1. `-snapshot` reads `session_id`, `cwd` and `prompt` from the object.
2. It commits the git worktree that holds `cwd`: every tracked change and
   every untracked file that `.gitignore` lets in, in a commit whose parent is
   HEAD.  The commit is built from a copy of the index, so the index, HEAD and
   every branch stay as they were.  The ref `refs/llt/<commit>` keeps the
   commit from git's garbage collection.
3. It writes `<repo>/pending/<session>`, a json object of the commit, the
   worktree's top and the prompt.
   It attaches the worktree's HEAD to `cc/<session>`.
4. The proxy records each call of the session as before.  The first call
   whose new messages hold a user text block equal to the prompt, both
   trimmed, starts the prompt's turn.  The proxy then writes a segment of
   type `snapshot`, whose parent is that turn's parent and which names the
   commit and the worktree.  It appends `<parent> <snapshot>` to
   `index/snapshot`, moves the ref `snap/<session>` to the snapshot, and
   deletes the pending file.

```bash
llt -show snap/<session>
git worktree add ../replay "$(llt -show snap/<session> | jq -r .commit)"
llt -eval:'Try it another way' snap/<session>
```

- `-snapshot` prints nothing on stdout, because Claude Code adds a prompt
  hook's output to the model's context.  A failure prints one
  `llt.snapshot_fail` line on stderr, and the prompt goes on.
- A `cwd` outside git, or an object with no session, leaves the repo as it
  was.
- A snapshot holds no messages, so its context is its parent's, and `-eval`
  on it continues the conversation the user saw.
- A prompt that never reaches the model as one text block, such as a slash
  command that Claude Code expands, leaves its pending file until the next
  prompt's snapshot replaces it.
- `-import` binds no snapshot, since a pending file belongs to a live session.
- A commit costs one copy of the index and one `git add -A`, about 40 ms in
  this tree.

### The repo's options
<a href="#the-repo-s-options"></a>

The file `config` in the repo holds the repo's options, one `lltdb.opts`
tuple.  It is written one option per line, `name: value`, under a line that
holds the option's comment, and a missing file means every option takes its
default.  The file may also hold `lltdb.model` tuples, one per line, each
giving a model another server
([The server of a model](#the-server-of-a-model)).  `llt -config` prints the
options and those tuples in that form; `llt -config -e` opens them in
`$EDITOR` and writes them back once they parse.

```bash
llt -config
llt -config -e
```

- An edit that does not parse, that names an option no field has, or that
  names a model `lltdb.model` lacks, ends the run and leaves the text in
  `config.edit` for another try; `config` keeps the options it had.
- A line whose first word holds no colon starts a tuple, so a tuple is either
  one ssim line or a type tag followed by `name: value` lines.
- The comments come from the schema under `data/`, so run `-config` from the
  top of a checkout.  Elsewhere it prints the options without them.
- `journal_days` is the days `-proxy` keeps journal day folders; 0 keeps every
  day.
- `port` is the port `-proxy` listens on and `-install -proxy` points Claude Code
  at when `-port` is -1, its default; 8417 by default.
- `model` is the model a turn asks when `-model` is empty, and the server of a
  call that names no model.  A model that neither `lltdb.model` nor
  `lltdb.modelalias` names ends the run.

### The status line
<a href="#the-status-line"></a>

`llt -status` reads the status object Claude Code writes to its stdin and
prints the line displayed above the prompt.  `.claude/settings.json` wires it
up:

```bash
cwd:~/src/wt/llt  nmod:38  Opus 5  ctx:148K  limit:200K  cost:$9.28  agents:2  tasks:3
```

`cwd` is the working directory and `nmod` the count of modified tracked files.
`ctx` and `limit` are the context window consumed and its size.  `cost` is what
Claude Code reports the session has cost so far.  `agents` and `tasks` count the
ones currently running.  A field that would read zero is omitted, so the line
stays short when little is happening.

The line carries no breakdown of that cost by category.  Claude Code reports the
cumulative figure as a single number and exposes no cumulative token split, so
the only breakdown computable from the status object describes the most recent
api request by itself.  That is a narrower question than the one a glance at a
status line asks, and the cumulative question is what `-analyze` answers, from
the transcripts rather than from this interface.

### Options
<a href="#options"></a>
#### -expr -- Expression; -log takes several, as git log takes revisions
<a href="#-expr"></a>

#### -session -- Regx of session ids or names to select
<a href="#-session"></a>

#### -dir -- Keep the sessions whose directory matches this regx
<a href="#-dir"></a>

The regx matches the absolute directory or the name the report prints for it, so
`-dir:.` selects the sessions of the current directory.  A `$PWD` passed here is read
as a pattern, where `_` matches any character.

#### -after -- Keep the sessions, or -list's refs, active after this time
<a href="#-after"></a>

#### -before -- Keep the sessions, or -list's refs, active before this time
<a href="#-before"></a>

#### -untimed_ttl -- Cache TTL to charge a write whose TTL the transcript lacks
<a href="#-untimed_ttl"></a>

#### -port -- Port -proxy and -replay listen on; 0 = any free one; -1 = the repo's option
<a href="#-port"></a>

The repo's `port` option, 8417 by default, serves a `-port` of -1.  Tests pass
`-port:0`, so they never read a repo's options.

#### -repo -- Repo directory: journal, segments, refs; .llt is made a link to ~/llt
<a href="#-repo"></a>

#### -ref -- Ref -eval and -run continue and move; with -list, a regx of the refs to list
<a href="#-ref"></a>

For `-eval`, `-i`, `-run`, `-show`, `-context` and `-log`, `-ref` is one ref name, and
an invalid name ends the run.  For `-list` it is a SQL regx, so
`-ref:recap/%` lists the recap refs.

#### -model -- Model -eval and -run ask; empty = the model of the repo's options
<a href="#-model"></a>

`-model` takes a model of `lltdb.model` or `lltdb.modelalias`.  `-eval` and
`-i` send each turn to its server; `-proxy` sends there each call whose model
`lltdb.model` lacks ([The server of a model](#the-server-of-a-model)).

#### -cred -- Credd credential whose key -eval and -run send
<a href="#-cred"></a>

#### -fork -- Session -eval and -run sign as, through -proxy: its key, betas and settings
<a href="#-fork"></a>

#### -list -- (action) List the refs, newest segment first
<a href="#-list"></a>

#### -analyze -- (action) Report cost per worktree and per model, as ssim tuples
<a href="#-analyze"></a>

#### -status -- (action) Print the claude code status line; its json arrives on stdin
<a href="#-status"></a>

#### -replay -- Answer every request with the response this journal file holds
<a href="#-replay"></a>

#### -install -- Link .llt to ~/llt and make the repo; -proxy: point Claude Code at -port
<a href="#-install"></a>

#### -proxy -- Serve -port and journal every api call, until killed; -install installs it
<a href="#-proxy"></a>

#### -eval -- (action) Evaluate one user turn, or @file holding it, and print the reply
<a href="#-eval"></a>

#### -i -- (action) Read turns from stdin, one per line, each continuing the last
<a href="#-i"></a>

#### -run -- (action) Carry out the llp procedure of this command, with no session
<a href="#-run"></a>

The command is a shell command line, run in the run's directory; name the
tool's `-llp` in it ([Carrying out an llp procedure with no
session](#carrying-out-an-llp-procedure-with-no-session)).

#### -answer -- With -run: take each model and user answer from this file of llt.run_answer
<a href="#-answer"></a>

`-answer:<file>` answers each aieval, agent and ask from the file's
`llt.run_answer` rows, in order, and makes no model call; an invoke runs its
hook either way.  A request with no row left, a row of another kind, and a row
left over when the procedure ends fail the run.  A test of an llp tool is one
`llt -run` line with an answer file, as comptest llt.Run is.

```
llt.run_answer  kind:llp.aieval  answer:hello
llt.run_answer  kind:llp.ask     answer:yes
llt.run_answer  kind:llp.agent   answer:'{"n":3}'
```

#### -maxstep -- With -run: the most requests one run answers
<a href="#-maxstep"></a>

A request past the cap fails the run with `llt.run_maxstep`, so a procedure
that asks again after every answer ends.

#### -timeout -- With -run: seconds each step may take: a run of a command, a hook, an answer
<a href="#-timeout"></a>

Each command, hook and agent runs under `timeout`, which kills it whole, and a
model's or the user's answer waits as long.  A step out of time fails the run
with `llt.run_timeout`.

#### -log -- (action; the default) Print the segments the expressions reach, newest first
<a href="#-log"></a>

#### -graph -- With -log: draw the graph of descent left of each row, as git log --graph
<a href="#-graph"></a>

#### -show -- (action) Print the segment the expression names, or each of a range, as JSON
<a href="#-show"></a>

#### -context -- (action) Print the context of the expression as JSON: system, tools, messages
<a href="#-context"></a>

#### -tasks -- (action) Print the task list the chain of the expression leaves
<a href="#-tasks"></a>

#### -name -- (action) Print the symbolic name of the segment: the nearest ref, ~N steps up
<a href="#-name"></a>

#### -set -- (action) Write the ref of this name to the one segment the expression names
<a href="#-set"></a>

#### -dump -- (action) Print each segment and ref of the repo
<a href="#-dump"></a>

#### -evallog -- (action) Print the eval log: every turn, or those that moved a ref
<a href="#-evallog"></a>

#### -import -- (action) Write segments and session refs of the journal files under this path
<a href="#-import"></a>

#### -config -- (action) Print the repo's options, .llt/config, with each field's comment
<a href="#-config"></a>

#### -e -- With -config: edit the options in $EDITOR, vi when unset, then write them
<a href="#-e"></a>

#### -n -- Print full segment ids; without -n a row shows each id's short form
<a href="#-n"></a>

#### -reindex -- (action) Write index/ again from the segments; the remedy for a bad index
<a href="#-reindex"></a>

#### -snapshot -- (action) Commit the worktree a prompt hook names, pending its model call
<a href="#-snapshot"></a>

#### -f -- (output) Format of -list and -log: an aligned table, or ssim tuples
<a href="#-f"></a>

#### -attach -- (action) Attach HEAD to the ref the expression names, else detach it there
<a href="#-attach"></a>
