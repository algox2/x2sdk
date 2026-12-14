## amc Reftype: Exec
<a href="#amc-reftype-exec"></a>

`Exec` is a **subprocess controller**.  Declaring a field as
`Exec` of some `command.X` ctype gives you a struct ready to
fork/exec/wait/kill that subprocess, with full control of its
stdin/stdout/stderr, timeout, exit status, and command-line
construction.  Every amc-generated executable gets a
`command.X_proc` companion ctype with an Exec field, so any
program can drive another binary as a child with two lines of
C++.

```ssim
dmmeta.field  field:acr_ed.FDb.abt  arg:command.abt  reftype:Exec  dflt:""  comment:""
```

The field name is the prefix of every generated function;
`arg:` is the command struct that the subprocess understands
(typically auto-generated for every amc executable).

### What it generates
<a href="#what-it-generates"></a>

Pre-amc phase `amcdb.gen:newfield_exec` adds three companion
fields to the parent struct:

| Field         | Type              | Meaning |
| ------------- | ----------------- | ------- |
| `<name>_path` | `algo::cstring`   | path to the executable, default `"bin/<cmdname>"` |
| `<name>_cmd`  | `command::X`      | the typed command line |
| `<name>_proc` | `algo_lib::FProc` | the child process, which algo_lib runs |

`algo_lib.FProc` holds the argv (`args`), the redirects
(`fstdin`, `fstdout`, `fstderr`, each a file, `<&fd`, `>&fd` or
`"|"`; `">&1"` merges stderr into the stdout pipe), the parent's
pipe ends (`to_stdin`, `from_stdout`, `from_stderr`), `pid` (0
when not running), `timeout`, `memlimitmb`, `coreaffinity`,
`pgroup`, `reaper`, `cmdpid` and the last wait `status`.

With `anonfld:Y` on the field, the storage fields are flattened
into the parent without the `<name>_` prefix — used when a
ctype is *itself* a subprocess wrapper (e.g., `command.X_proc`,
whose child is `proc`).

### Ssim inputs
<a href="#ssim-inputs"></a>

Required:

- `dmmeta.field` with `reftype:Exec`.  `arg:` must be a `command.X`
  ctype that has a `cfmt:Argv` with `print:Y` — otherwise amc
  refuses with `amc.noargv`.

That is the entire requirement.  The companion `_path`, `_cmd`
and `_proc` fields and the tfunc functions come for free.

### Generated functions
<a href="#generated-functions"></a>

Source: `cpp/amc/exec.cpp`.

| Tfunc            | Generated function                        | Effect |
| ---------------- | ----------------------------------------- | ------ |
| `Exec.Init`      | (folded into parent init)                 | Sets `_proc.closefd`, so the child keeps descriptors 0, 1 and 2 only. |
| `Exec.Start`     | `int <name>_Start(P&)`                    | If `_proc.pid==0`, fill `_proc.args` and call `algo_lib::ProcStart`; return 0 or the errno. |
| `Exec.Exec`      | `int <name>_Exec(P&)`                     | Fill `_proc.args` and call `algo_lib::ProcExec`: start, wait, return the wait status. |
| `Exec.ExecX`     | `void <name>_ExecX(P&)`                   | Fill `_proc.args` and call `algo_lib::ProcExecX`, which throws `algo_lib.exec` on a nonzero exit. |
| `Exec.ToCmdline` | `algo::tempstr <name>_ToCmdline(P&)`      | Return the path, the `cmd` printed as argv and the file redirects as one shell line. |
| `Exec.ToArgv`    | `void <name>_ToArgv(P&, StringAry& args)` | Build the `argv` array in `args` (skipping defaulted fields). |
| `Exec.Execv`     | `int <name>_Execv(P&)`                    | Fill `_proc.args` and call `algo_lib::ProcExecv`, which replaces this process. |

amc generates no wait or kill: call `algo_lib::ProcWait(x.<name>_proc)`
and `algo_lib::ProcKill(x.<name>_proc)`.  The destructor of
`algo_lib.FProc` kills a child still running.

### How it works
<a href="#how-it-works"></a>

`algo_lib::ProcStart` does the unix dance:

```bash
fork() -> 0:                       // child
  algo_lib::DieWithParent();       // prctl(PR_SET_PDEATHSIG) on linux
  if (timeout > 0) alarm(timeout);
  apply_redirect(fstdin , 0);
  apply_redirect(fstdout, 1);
  apply_redirect(fstderr, 2);
  execv(args[0], args);            // argv built from the cmd struct
  _exit(127);                      // if execv returns, failed
fork() -> pid:                     // parent
  proc.pid = pid;
```

The redirect syntax in `proc.fstdin/fstdout/fstderr` follows the
shell:

- `"file"` — same as `>file` for stdout, `<file` for stdin
- `">file"` — overwrite
- `">>file"` — append
- `">&fd"` — duplicate from fd

`DieWithParent` ensures the child is reaped if the parent
crashes — no run-away processes.

For amc-generated commands (target has `ccmdline`), `ToArgv`
uses the compact `-name:value` form.  For plain CLI commands
without a `ccmdline`, it falls back to the two-token
`-name value` form.

### Pitfalls
<a href="#pitfalls"></a>

- **The wrapped ctype needs `cfmt:Argv`.**  amc errors out
  with `amc.noargv` if there is no Argv printer for the
  command type.
- **Destruction kills the child.**  Letting a `_proc` struct go
  out of scope while the subprocess is running terminates the
  subprocess with SIGKILL.  This is usually what you want
  (no leaks), but if you intend to fire-and-forget, decouple
  the lifetimes (e.g., via `posix_spawn` directly).
- **Defaults are stripped from argv.**  `ToArgv` only emits
  flags whose value differs from the field default.  If you
  set a value equal to the default, it will not appear on
  the wire.  Defaults inherited by the target are
  responsible for the same default.
- **Pipe redirects.**  Set a redirect to `"|"` and `_Start`
  creates a pipe and exposes the parent end on `proc`:
  `proc.fstdin="|"` → write to `proc.to_stdin`; `proc.fstdout="|"`
  → read from `proc.from_stdout`; `proc.fstderr="|"` → read from
  `proc.from_stderr`.  To merge stderr into the stdout pipe, set
  `proc.fstdout="|"` and `proc.fstderr=">&1"`.  `algo_lib::ProcWait`
  closes the fds (and thus `ProcKill` and destruction), so no
  manual cleanup is needed.  Drain the read ends before
  `ProcWait` and close `proc.to_stdin` (or call `ProcWait`) to
  send EOF — pipes have finite buffers and can deadlock
  otherwise.  Unix only (`dospawn` on WIN32 ignores `"|"`).
- **`ProcWait` blocks.**  Read from `proc.from_stdout` in a loop,
  or use an async I/O loop, if you need to do other work while
  the child runs; `algo_lib::ProcReapQ` reaps without blocking.
- **`Execv` uses `bin/<cmdname>`.**  `_path` defaults to
  `bin/<cmdname>` — adjust before `_Start` if you need a
  different binary.
- **Stdin defaults to inheriting.**  An unset `proc.fstdin` leaves
  the child's stdin attached to the parent's; redirect
  explicitly to `"</dev/null"` if you want it closed.
- **The child keeps descriptors 0, 1 and 2 only.**  `_Start`
  closes every other descriptor of the parent at the exec; pass
  data to the child through a redirect of 0, 1 or 2.

### See also
<a href="#see-also"></a>

- [Reftypes index](/txt/exe/amc/reftype.md)
- [Subprocess invocation (feature page)](/txt/exe/amc/exec.md)
- [Command-line parsing](/txt/exe/amc/cmdline.md) — the `cfmt:Argv` requirement
- Source: `cpp/amc/exec.cpp`
- Tfunc records: `acr 'tfunc:Exec.%'`

### Example
<a href="#example"></a>

Driving the `abt` build tool from a parent process:

```c++
command::abt_proc abt;
abt.cmd.target = "atf_unit";
abt.cmd.build  = true;
abt_ExecX(abt);                    // throws on non-zero exit
```

Capturing the output of a subprocess line-by-line:

```c++
command::abt_proc abt;
abt.cmd.target = "%";
abt.cmd.list   = true;
abt.proc.fstdout = "|";            // capture stdout through a pipe
abt_Start(abt);
ind_beg(algo::FileLine_curs, line, abt.proc.from_stdout) {
    out1 << line << eol;
} ind_end;
algo_lib::ProcWait(abt.proc);
```
