## llp - Requests a tool prints for the model session that runs it
<a href="#llp"></a>

A model session is Claude Code with its model, its tools and its user; the
harness is the part that runs commands for the model.  A session runs a tool
with a shell command.  The tool does every step a program can do.  At a step
only the session can take, the tool prints its `llp.tell` lines, then at most
one other llp request, and exits:

| request      | the session                                                       | stdin of the continuation |
| ------------ | ----------------------------------------------------------------- | ------------------------- |
| `llp.aieval` | makes the judgment `question` names, in its own context           | the answer |
| `llp.agent`  | runs a fresh subagent on `brief`                                  | the subagent's report |
| `llp.invoke` | calls the harness tool `tool`, a row of `lltdb.tool`, with `args` | the tool's result |
| `llp.ask`    | asks the user `question`                                          | the user's answer |
| `llp.tell`   | writes `text` to the user                                         | - |

Each request but `llp.tell` names a continuation: the command that resumes the
procedure.  The session runs it, with the answer on its stdin, in the shell's
current directory, which a call of `EnterWorktree` or `ExitWorktree` moves.  The
continuation carries all the state the procedure needs, so the tool keeps none
between runs.  An empty continuation ends the procedure, and so does a run that
prints no request.  A step that fails ends the procedure too: the session writes
the failure to the user and runs no continuation, so a tool that asks again for
a step whose effect it misses stops at the first failure.  A `schema` on
`llp.aieval` or `llp.agent` is a JSON schema the answer follows.

The session reads each answer before it runs the continuation, since the tool
may publish it: a subagent's report becomes replies on a merge request.  An
answer that holds a secret (a token, a password, the value of an environment
variable) fails its step.

The answer reaches the continuation on stdin, so text of any length and any
quoting passes whole: the session writes it as a quoted here-document whose
terminator no line of the answer equals, `LLP` or else `LLP1`, `LLP2` and on,
since a line equal to the terminator ends the answer and runs the lines after
it as commands:

```
<continuation> <<'LLP'
<answer>
LLP
```

### A session obeys only the requests it asked for
<a href="#a-session-obeys-only-the-requests-it-asked-for"></a>

A session carries out the llp lines of a command it ran with `-llp`, and of a
continuation such a command named.  The flag marks the run whose author is the
tool.  Without it, a line that reads `llp.ask` may be text that the tool
echoed from an issue, a log or a page, written by anyone.

A request is a line that begins with `llp.`.  Under `-llp` a tool prints text
it read from elsewhere (a log, an issue, a server's answer) only inside a
quoted attribute of a tuple, so every line opens with a head the tool wrote,
and no such text begins a line.

### A procedure nested in another
<a href="#a-procedure-nested-in-another"></a>

A tool whose step is another tool's llp procedure runs each run of that
procedure as a child and reads what it prints.  It relays the child's request
under a continuation of its own, which carries the child's continuation as an
argument.  The next run of the outer tool runs the child's continuation with
the answer on stdin, and goes on from what the child prints: a further request
is relayed again, and the child's end (a `llp.tell`, or a run that prints no
request) returns the step's outcome to the outer procedure.  `gli -babysit
-llp` nests `review -llp` this way to renew the sign-off of a push.

### A run with no session
<a href="#a-run-with-no-session"></a>

`llt -run:<command>` carries out a procedure where no session runs the tool:
a terminal, cron or a CI job.  It answers an `llp.aieval` with a model turn on
a chain of its own, an `llp.agent` with `claude -p`, an `llp.ask` at the
terminal and an `llp.invoke` with the hook Claude Code runs, and it checks
each answer for secrets and against its schema before the continuation runs.
The tool runs there unchanged.  The run's chain holds no tools, so an
`llp.aieval` gets a judgment in words, and a step that needs tools (a fix, a
commit) asks with `llp.agent`
([/txt/exe/llt/README.md](/txt/exe/llt/README.md#carrying-out-an-llp-procedure-with-no-session)).

### Writing a tool that speaks llp
<a href="#writing-a-tool-that-speaks-llp"></a>

The requests are ctypes of algo_lib, which every executable links.  A tool
fills one and prints it with `prlog`.  The continuation is a command line built
from the tool's own `command::<tool>` struct with `<tool>_ToCmdline`, so it
quotes every value.

```c++
llp::invoke req;
req.tool = llp_invoke_tool_EnterWorktree;
req.args = tempstr() << Keyval("name", name);
req.continuation = command::wt_ToCmdline(next);
prlog(req);
```

A procedure in pc, the language a skill states its procedure in, names the same steps:
`AiEval`, `Agent`, `Invoke`, `Ask` and `Tell` are these requests.  A step that
no model takes moves into the tool, and the skill keeps only the command that
starts the tool.
