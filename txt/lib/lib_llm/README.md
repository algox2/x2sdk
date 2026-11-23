## lib_llm - Hold a model session and run each AiEval as a turn on it
<a href="#lib_llm"></a>
A program that asks a model calls this library, which alone launches claude.  The
session is a record, `lib_llm.FSession`, in a pool with a hash on its id, and
every action on it is a function that takes it.  `lib_llm::CreateSession` makes
one with a fresh uuid.  The caller sets the fields that shape its turns: the
directory claude starts in, the claude to run, the model, the permission mode,
the tools, one more directory, and the `--settings` json.  An AiEval is one
turn on the session, and its context carries over to the next turn.

| function                                    | what it does |
| ------------------------------------------- | ------------ |
| `CreateSession()`                           | a new session with a uuid; `session_Delete` ends it and kills a turn in flight |
| `StartEval(session, in, out, err, schema)`  | start the next turn as `session.proc`: the first names the session (`--session-id`), each later one resumes it (`--resume`) |
| `StopEval(session)`                         | stop a turn still running, then kill every process the session started |
| `FinishEval(session, out)`                  | read the turn's answer: `subtype`, `answer`, `is_error`, `refused`, and add its cost, tokens and models to the session |
| `Eval(session, prompt, schema, secs, stem)` | one turn to its end, for a caller with no loop of its own |
| `KillSession(id)`                           | kill every process whose environment carries `LLM_SESSION=<id>`, for a session whose owner died |

A turn is `claude -p --output-format json` with the prompt on stdin and claude's
json result as the answer.  With a schema, `--json-schema` makes the answer typed,
and `session.answer` is the `structured_output` as one line of json.  Without
one, the answer is the `result` text.  A turn reads only the settings on its
command line, and runs with no MCP servers and no slash commands.  The task,
wake-up and timer tools are withheld, since a turn ends with its answer.  The
process runs in its own process group under the mark `LLM_SESSION=<id>`, so
`StopEval` and `KillSession` reach the commands claude started in groups of their
own.

When `~/.claude/settings.json` names `env.ANTHROPIC_BASE_URL`, which
`llt -install -proxy` writes, each turn carries it in its `--settings` env.  The
session then goes through the llt proxy whenever the user's own sessions do,
unless the session's settings name another url.

The cost on the session is what claude reports per turn.  The exact cost uses the
proxy's journal where it has one and the transcript otherwise, keyed by the same
id: `llt -analyze -session:<session>`.  `lib_llm._db.dry_run` prints each turn's
command and each kill as `lib_llm.dry_run` and starts and kills nothing.

`review` runs its review as a list of turns on one session (read, find and
verify, then grade when the run found something and judge when the task file
holds tasks), each turn one `Eval` with its own answer schema
(txt/exe/review/README.md); a tool that needs one
answer asks one turn.
A turn's `is_error` is the error flag of claude's answer, which carries `subtype`
`success` when the API refused the turn, as for a logged-out user: a caller
judges a turn by both.

The unit test `atf_unit lib_llm.Eval` runs a session's turns on a stub claude: a
first turn, a resumed turn with a schema, a logged-out answer, and a turn whose
fork fails.
