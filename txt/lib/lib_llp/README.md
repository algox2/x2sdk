## lib_llp - The llp file: a tool asks its reqs there, a harness answers them, checked
<a href="#lib_llp"></a>
lib_llp holds both sides of the llp file
([/txt/protocol/llp/README.md](/txt/protocol/llp/README.md#the-llp-file)), one
append-only file of `llp.req` rows per invocation, which it folds into
`lib_llp::_db.req`, a req a record, indexed by key in `ind_req`.

- The tool's side: `Open` takes the run lock of the file its `-llp` flag names
  (`llp.busy` naming the holder's pid when another run holds it) and reads it;
  `Ask` returns a req, posting it when the file lacks it (`llp.mismatch` when
  the key holds another question); `Tell` posts a req the run never waits on;
  `Note` keeps a value across runs; `PendingQ` says whether a req the run
  asked is open, so the tool returns; `Return` and `Fail` answer the head.
- The harness's side: `Create` writes the head of an invocation; `Load` reads
  a file; `Fill` writes an answer, checked by `CheckAnswer`; `HolderPid` names
  the run that holds the lock; `GetNext` says what the harness does next (done,
  wait, answer, run); `GetRunCmd` and `GetChildPath` give the command of a run
  and the file of a child invocation.

A process that holds a run lock reads and writes its file only through the
locked descriptor, since closing any descriptor of a file drops the POSIX
locks the process holds on it; so it loads no file, and `Close` ends its run.

Every harness checks an answer the same way before it writes it.
`lib_llp::CheckAnswer` passes an answer to a req with a schema only when it
parses as JSON that follows it (its `type`, `required`, `properties`, `items`
and `enum`; `lib_llp.schema`), a Markdown code fence around it dropped, and
refuses an answer that holds the value of a variable a `dev.cred` row names
(`lib_llp.secret`, naming the variable, never the value).
`lib_llp::AddSchema` appends the schema to a question, as a turn asks it.
