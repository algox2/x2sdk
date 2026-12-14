## llp - A simple protocol for running AI-enabled tools from any harness
<a href="#llp"></a>

An AI-enabled tool needs a model or a person for some of its steps.  With llp,
the tool does every step a program can do itself; at a step only a model or a
person can take, it writes a question into a file and exits.  The harness, the
program that runs commands for a model (Claude Code, `llt`, an lltui llp task
or any other), writes the answer into the same file and runs the tool again.
So the tool links no model client, holds no credentials, and runs under any
harness that answers.

### The llp file
<a href="#the-llp-file"></a>

Each invocation of a procedure has one file, `<name>.llp`, which every run of
the invocation shares; the name is the invocation's tag.  The file holds rows
of one tuple, `llp.req`, which the tool and the harness fill in together: the
tool writes a question, the harness writes its answer into the same req.

| attribute | writer  | value |
| --------- | ------- | ----- |
| `req`     | both    | key: the head's is the invocation's name, a step's names the step |
| `to`      | tool    | who answers (below) |
| `text`    | tool    | the question, a brief, a tool's arguments, or a command |
| `schema`  | tool    | JSON schema the answer follows |
| `chain`   | tool    | harness context a `to:model` req continues |
| `model`   | tool    | model to answer with, an `lltdb.model` id or short name |
| `branch`  | tool    | branch whose worktree the req's sub-task works in |
| `resp`    | harness | the answer, or the error; the tool's own for the head and a note |
| `state`   | both    | `open`, `ok` or `err` |

| `to`          | harness action |
| ------------- | -------------- |
| `model`       | answers in the session's context, or in the chain `chain` names |
| `agent`       | runs a fresh context on the brief `text` |
| `user`        | asks the user |
| `tell`        | shows `text` to the user and answers `ok` |
| `tool:<name>` | calls the harness tool `<name>`, a row of `lltdb.tool`, with `text` |
| `proc`        | runs the llp procedure whose command is `text` (nesting, below) |
| `hold`        | nothing to answer: the tool's claim on the worktree's land slot (below) |
| empty         | nothing: a note, the tool's memory across runs |

An `agent` or `proc` req may name the kind of sub-task after a colon: `:rewrite`
runs it in a sandbox whose commits rewrite the branch, landed by compare-and-swap
while it holds the worktree's land slot (glmr's squash and conflict fix);
`:control` runs it on the worktree itself, which it reads and never moves
(glmr's review).  With none, the sub-task works in a sandbox whose commits land
on the branch.

The attribute `branch` names that branch: a procedure that works on another
branch than its harness's own (`glmr -prep -branch:<b>` run from a task of
another worktree) names it on each req, so the sub-task works in a copy of that
branch and lands its commits there.  An empty `branch` names the harness's own.

- The req `hold`, `to:hold`, says whether the procedure holds the land slot
  of the worktree of its `branch`, the harness's own when empty: the tool
  writes it itself, `ok` with `resp` `Y` or `N` (lib_llp's Hold).  While the last one says `Y` and the head is open, a
  harness with a land slot lands no work in the worktree but the procedure's
  own sub-tasks; glmr says `Y` before its squash and `N` after its push, so
  the review signs off the head the push sends.  A harness with no land slot
  reads past it.
- A req of the tool is `open` until the harness answers it `ok` or `err`; a
  harness writes `open` again to ask a failed req again.
- A tell is a `to:tell` req the tool never waits on; the harness shows it once
  and sets it `ok`, so a rerun shows it no more.  Its own `to` value tells it
  from a `to:user` question, on which the tool waits.
- An `ok` answer to a req with a schema parses as JSON that follows it, and no
  answer holds the value of a variable a `dev.cred` row names.
- A `to:model` answer that breaks the req's schema on its first ask goes
  `open` again with the error as its `resp`, and the harness asks the same
  chain once more, the error before the question (lib_llp's RetryQ and
  AskText); a second answer that breaks it fills the req `err`.  A model may
  leave out a required field, and one more ask with the error mends that
  where no API can enforce the schema, since lltui answers several reqs in
  one turn.

Writers only append, one whole row per `write`.  A req's value is its rows
folded in file order: an attribute of a later row overrides the same attribute
of an earlier one, so a question and its answer are two rows of one tuple.
Every row ends with its `state`, so a row a crash or a full disk tore reads no
state, and the fold skips it; a writer starts a fresh line when the file does
not end in a newline.

The head is the req whose key is the invocation's name: the caller writes it
first, `to:proc` with the command as its `text`, and the tool answers it when
the procedure ends, `ok` with the result or `err` with the cause.  A file
holds the whole state of an invocation: a harness that restarts reads it and
goes on.

```
llp.req  req:mr  to:proc  text:"glmr -prep -branch:x"  state:open
llp.req  req:squash.1  to:model  text:"Write the commit message ..."  state:open
llp.req  req:squash.1  resp:"glmr: ..."  state:ok
llp.req  req:mr  resp:"pushed !1492"  state:ok
```

### A run and its lock
<a href="#a-run-and-its-lock"></a>

The harness runs the head's command with `-llp:<file>` added and stdin from
`/dev/null`: the tool reads every answer from the file.  A run holds a POSIX
write lock on the file for its whole life, which ends with the process, so a
lock is never stale and names its holder's pid.  A second run of the same file
fails as `llp.busy pid:<pid>` and writes nothing.

A run asks its questions by key.  A key the file holds returns the req as it
stands, with the answer once the harness wrote it, so each rerun goes through
the steps already answered and stops at the first open one.  A key the file
holds with another question fails as `llp.mismatch`: a tool keys each step
(`review.3`) and keeps its memory in notes, never in its arguments.

### What the harness does next
<a href="#what-the-harness-does-next"></a>

The harness decides from the file alone, in this order:

| file state                       | harness action |
| -------------------------------- | -------------- |
| the head is `ok` or `err`        | done |
| a req besides the head is `open` | answers each open req |
| a run holds the lock             | waits for it to exit |
| none of these                    | runs the head's command |

A run that exits nonzero without answering the head gets `err` in the head
from the harness.  To run a failed invocation again, the harness writes
`open` to the head, or to the failed req.

### A procedure nested in another
<a href="#a-procedure-nested-in-another"></a>

A `to:proc` req of key `k` in the file of `<name>` starts a child invocation
whose file is `<name>.k.llp` beside it and whose head is that req: the harness
makes the child's file, runs the child as it runs any invocation, and copies
the child's head answer into the parent's req.  The child's name follows from
the parent's, so a harness that restarts finds the same child.

### Writing a tool against the file
<a href="#writing-a-tool-against-the-file"></a>

lib_llp ([/txt/lib/lib_llp/README.md](/txt/lib/lib_llp/README.md)) holds both
sides.  A tool opens the file of its `-llp` flag, asks, and returns from Main
while a req it asked is open:

```c++
lib_llp::Open(_db.cmdline.llp);
lib_llp::FReq &msg = lib_llp::Ask("squash.1", "model", question);
if (msg.state == llp_State_ok) {
    Squash(msg.resp);
    lib_llp::Return("squashed");
}
```

### A harness with no C++
<a href="#a-harness-with-no-c-"></a>

`llt -llp:<file>` prints the open reqs of a file, else its head, and
`llt -llp:<file> -req:<key> -resp:<answer>` writes an answer (the section
Answering an llp file of the llt README).

### The harnesses
<a href="#the-harnesses"></a>

Three harnesses run the same tool unchanged; each answers a req by its `to`:

| `to`          | a Claude Code session     | `llt -run`                    | an lltui llp task |
| ------------- | ------------------------- | ----------------------------- | ----------------- |
| `model`       | a judgment in its context | a turn on the run's one chain | a turn of the task, or of its chain sub-task |
| `agent`       | a subagent                | `claude -p` on the brief      | a turn of the task, or a sub-task |
| `user`        | a question to the user    | a line read at the terminal   | the next line typed to the task |
| `tell`        | text to the user          | the text, printed             | a line of the task's transcript |
| `tool:<name>` | the tool's call           | the hook Claude Code runs     | `err` `lltui.llp_tool` |
| `proc`        | a run of the child file   | a run of the child file       | a sub-task on the child file |

- A Claude Code session, as a skill directs it, runs the tool and answers
  each req with `llt -llp:<file> -req:<key> -resp:<answer>` (above).
- `llt -run:<command>` carries out a procedure where no session runs the tool:
  a terminal, cron or a CI job.  Its chain holds no tools, so a `to:model` req
  gets a judgment in words, and a step that needs tools (a fix, a commit) asks
  `to:agent`.  It answers `EnterWorktree` and `ExitWorktree`, and fails every
  other tool (the section Carrying out an llp procedure with no session of the
  llt README).
- lltui runs `/task <name> -create -llp <command>` as an llp task whose whole
  state is its file; a sub-task works in a sandbox, on the worktree as a
  control task, or as a rewrite that holds the worktree's land slot, as the
  kind after the colon says, in the worktree of the branch the req names
  (the llp procedures section of the lltui README).

Every harness checks an answer before it writes it (lib_llp's CheckAnswer): an
answer to a req with a schema follows it, and no answer holds a secret.

A procedure in pc, the language a skill states its procedure in, names the
same steps: `AiEval` is a `to:model` req, `Agent` a `to:agent` req, `Invoke`
a `to:tool:<name>` req, `Ask` a `to:user` req and `Tell` a `to:tell` req.  A
step that no model takes moves into the tool, and the skill keeps only the
command that starts the tool: the mr-prep skill runs `glmr -prep -llp`, which
asks `to:model` for the squash message and `to:agent` for a fix.
