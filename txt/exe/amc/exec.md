## amc Subprocess Invocation
<a href="#amc-subprocess-invocation"></a>

Using field `reftype:Exec` allows you to generate a subprocess control structure
for any target. A default one is already provided for each possible target T, called
`command.T_proc`.

Here is one such generated struct for `amc` itself:

```c++
inline-command: amc command.amc_proc | grep -B 6 '};'
struct amc_proc { // command.amc_proc: Subprocess: Algo Model Compiler: generate code under include/gen and cpp/gen
    algo::cstring     path;   //   "bin/amc"  path for executable
    command::amc      cmd;    // command line for child process
    algo_lib::FProc   proc;   // child process: redirects, pid, status; algo_lib runs it
    // func:command.amc_proc..Ctor
    inline               amc_proc() __attribute__((nothrow));
};
```

The generated fields are:
- `path`: path to the executable. Defaults to `bin/target` but can be customized
- `cmd`: the command line, to be filled out before executing
- `proc`: the child process, an `algo_lib.FProc`, which algo_lib starts, waits for and kills.
  Its fields:
  - `fstdin`, `fstdout`, `fstderr`: strings describing redirects. By default, empty.
    If non-empty, can be:
    - `filename`
    - `>filename`
    - `>>filename`
    - `<filename`
    - `>&fd`
    - `|`, a pipe (below)
  - `pid`: if the subprocess is running (see `_Start()`), this contains the subprocess pid
  - `timeout`: maximum subprocess runtime, can be specified before starting (produces `alarm()` when hit)
  - `memlimitmb`, `coreaffinity`, `pgroup`, `reaper`: the child's memory ceiling, CPUs, process group
    and init, set before starting
  - `status`: wait status of the subprocess, if it has exited
  - `cmdpid`: host pid of the command

The generated functions that run the child fill `proc.args` from `path` and `cmd` and call algo_lib:
* _Start(): If `proc.pid` is zero, start the subprocess (`algo_lib::ProcStart`) using the specified
  command line, timeout, and redirects.
  The child keeps descriptors 0, 1 and 2 only; every other descriptor of the parent closes at the exec
  (`proc.closefd`, which the generated Init sets).
  After the process is started, it will run until:
  - it exits by itself
  - timeout occurs. The child calls `alarm` before `exec()` if the timeout is non-zero.
  - `algo_lib::ProcKill(x.proc)` is called. This also occurs when the field is destroyed or the parent
    process exits. Every child calls `algo_lib::DieWithParent()` before `exec()` to ensure the child dies
    when the parent dies. This prevents run-away processes.

* Pipe redirects: set `proc.fstdin`, `proc.fstdout`, or `proc.fstderr` to `"|"` and `_Start` creates a
pipe, exposing the parent end as `proc.to_stdin` (write), `proc.from_stdout` (read), or
`proc.from_stderr` (read). The fds are closed by `algo_lib::ProcWait`. Reading a subprocess's output
line-by-line:
```c++
    abt.proc.fstdout = "|";
    abt_Start(abt);
    ind_beg(algo::FileLine_curs,line,abt.proc.from_stdout) {
        out1 << line << eol;
    }ind_end;
    algo_lib::ProcWait(abt.proc);
```
To merge stderr into the same pipe, also set `abt.proc.fstderr = ">&1"`.

* `algo_lib::ProcKill(x.proc)`: Kill the subprocess with signal 9 and reap it.

* `algo_lib::ProcWait(x.proc)`: Wait for the subprocess to exit.

* _Exec(): Start the subprocess and wait for it (`algo_lib::ProcExec`); return its wait status.

* _ExecX(): Execute and throw exception if exit status is non-zero (`algo_lib::ProcExecX`)

* _Execv(): Replace this process with the subprocess's program (`algo_lib::ProcExecv`)

* _ToCmdline: Return the subprocess command line, with its file redirects, as a shell line

### Example
<a href="#example"></a>

Here is a full example of invoking a subprocess:

```bash
// create json compile database
command::abt_proc abt;
Regx_ReadSql(abt.cmd.target,"%",true);
abt.cmd.uname       = uname;
abt.cmd.cfg         = dev_Cfg_cfg_release;
abt.cmd.compiler    = compiler;
abt.cmd.arch        = "x86_64";
abt.cmd.jcdb        = project;
abt_ExecX(abt);
```
