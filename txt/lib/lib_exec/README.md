## lib_exec - Build and run a dag of subprocesses with N parallel jobs
<a href="#lib_exec"></a>
lib_exec runs a graph of shell commands as child processes.  A caller makes each command with
`NewCmd`, which also records the commands it waits for, and runs the whole graph with
`SyscmdExecute`, at most `maxjobs` at once.  A command whose prerequisite failed does not
run and fails with `fail_prereq`.

### Output
<a href="#output"></a>

Each command writes its stdout and stderr to temporary files.  lib_exec prints a command's
output and, when it failed or wrote stderr, its command line, if `show_out` is set.  It prints
in the order the commands were issued; with `complooo`, in the order they end.

### The end of a command
<a href="#the-end-of-a-command"></a>

A command records `start_time` when it starts and `elapsed`, its wall time, when lib_exec
reaps it.  Its hook `h_complete` runs once as it ends, in the order the commands end, whether
it ran or not (a dry run, a failed prerequisite).  The hook sees the final status, and the
output files are still open.  lib_exec calls the hook before it prints the command's output.
`SyscmdExecute` returns only after the last command ends, so a caller that reports each
command as it ends does so from the hook.

### Time limit
<a href="#time-limit"></a>

A command with `maxtime` gets SIGALRM after that many seconds of wall time.  It ends with
status 1 and `signal` SIGALRM.  A timed command leads a process group of its own, which lib_exec
hands to the algo_lib watcher (`WatchGroupMaybe`): the watcher kills the group with SIGKILL at
`maxtime`, or once the calling tool ends, however it ends (Ctrl-C, a kill, an exit), so no
process the command started outlives either.  A timed command gets no signal from the terminal
and must not read the terminal.

### ssh connection sharing
<a href="#ssh-connection-sharing"></a>

An ssh config that shares one connection per host (`ControlMaster`, `ControlPath`) makes ssh
bind a master socket at the control path, and ssh exits 255 when that directory refuses the
socket, as in a session that guards `~/.ssh`.  `GetSshFresh` reads `ssh -G <host>` and binds,
then removes, a probe socket in the control path's directory; it answers true only when the
bind fails, and the caller then passes `SshFreshOpts`, `-o ControlMaster=no -o
ControlPath=none`.  A caller asks it once per host per run, and shares everywhere else.
