## Userproc confinement
<a href="#userproc-confinement"></a>

A userproc runs a command on a node for a principal ([userproc.md](/txt/x2/userproc.md)).
The node runs the command under one of three isolations, which decides what the
command can reach:

| isolation    | the command runs                            | it reaches |
| ------------ | ------------------------------------------- | ---------- |
| `confined`   | in a jail the node builds                   | its own directory, read-only system files, the network |
| `byoj`       | in a container registered for the principal | what the container holds |
| `unconfined` | as the cluster's operating system account   | everything that account reaches |

`byoj` stands for "bring your own jail".  The principal's own container is the
jail, so what the command reaches is the container owner's decision.

The isolations run from `confined`, which isolates most, through `byoj` to
`unconfined`.  The topology sets a ceiling, the loosest isolation that a
command of the cluster may run under.  The ceiling is fixed when the filesystem
is created, and no command loosens it afterwards.

### Principals and the operating system account
<a href="#principals-and-the-operating-system-account"></a>

This page uses two kinds of identity.  A principal is an x2 identity: a user
such as `root`, `bench` or `alice`, or a role such as `admin`.  The cluster's
operating system account is the host account that every process of a node runs
as.  To keep the two apart, this page writes x2's `root` for the user, and the
host's root for uid 0.

The cluster's account owns the instance directory with every principal's
token, the stores and the shared memory rings ([security.md](/txt/x2/security.md#the-cluster-s-operating-system-account)).
So an unconfined command can read x2's `root` token and act as x2's `root`.
Where the cluster's account also holds passwordless sudo, the command can act
as the host's root as well.

### Who sets the isolation
<a href="#who-sets-the-isolation"></a>

A command runs under the strictest of three settings:

- **The topology's ceiling**, its `confine` attribute.  Set it when you create
  the filesystem, as in `x2sup -temp -topo_opts:confine:confined`.  `topo
  -update` refuses the attribute, so even x2's `root` keeps the ceiling it
  found.  A topology that names no ceiling is `confined`.  The development and
  benchmark topologies in the tree name `unconfined`.
- **The principal's isolation**, which only x2's `root` sets, with
  `user <name> -update -confine:<isolation>`.  The value is `confined`,
  `unconfined`, or `byoj:` followed by the container.  A new user is
  `confined`.  By default, x2's `root` and `bench` users are `unconfined`, and
  `bench` is disabled until x2's `root` enables it
  ([user](/txt/protocol/x2cmd/user.md)).
- **The definition's own**, `userproc <name> -create -confine:<isolation>`,
  which may only narrow.  x2's `root` runs a service confined this way.

The `admin` role holds every capability, and no capability sets an isolation.
So a user in the `admin` role stays as confined as x2's `root` made it.  A
credential is a way to run as its principal, so x2's `root` alone mints a token
for, or sets the password of, a user whose isolation is looser than the
caller's.  Without that rule, a user in the `admin` role could mint a token for
`bench` and run unconfined commands as `bench`.

The ceiling passes over the office's residents.  A resident is one of the
platform's own programs, such as the usage reporter or a sniffer, that the
genesis or the office writes under x2's `root`.  The isolation of x2's `root` still bounds it.

Only the principal's isolation names a container.  When the ceiling or the
definition asks for `byoj` and the principal's isolation names no container,
the command runs `confined`.

`user` lists each principal's isolation, and `userproc` lists the isolation
each command runs under.  The supervisor reads it again at every start, so a
principal that x2's `root` narrows runs narrower from its userprocs' next
restart on.

NOTE: a native-api userproc runs only unconfined.  Its child opens the node's
shared memory rings itself, and an isolated child would need rings of its own.
A create of a native-api userproc for any other isolation is refused, and the
adapter modes `text`, `bin` and `pty` take every isolation.

### What a confined command reaches
<a href="#what-a-confined-command-reaches"></a>

A confined command starts in `<instance>/userproc/<user>.<name>`, its own
directory.  That directory is also its `HOME` and holds its `TMPDIR`, and it
outlives the command, so a restart finds what the last run wrote.  The
principal is part of the name, so a userproc that another principal creates
later under the same name starts in a directory of its own.  The command reads
the system's programs, libraries and configuration (`/usr`, `/bin`, `/lib`,
`/etc` and `/opt`) and the cluster's own programs.  It also reads the host's
processor and memory figures, `/proc/cpuinfo`, `meminfo`, `stat` and `loadavg`
and `/sys/devices/system/cpu`, since every program of the cluster reads them as
it starts.  It uses the null and random devices, and a `-t:pty` command uses its
own terminal, as its path and as `/dev/tty`.  A command over pipes has no
controlling terminal, so a supervisor run in an operator's terminal hands the
command none of it.

The kernel refuses it every other path: the instance directory with its tokens
and stores, the shared memory rings in `/dev/shm`, the home directories, every
other terminal, and every process's entries in `/proc`, its own included, so it
reads no other process's command line.  It starts holding its input, its
output and its errors, and no other descriptor.  Its environment holds `PATH`,
`HOME`, `TMPDIR`, `LANG` and `TERM`, and no variable that names the instance.
The jail sets the kernel's no-new-privileges flag, so sudo and every other
setuid program run with the command's own rights.

The command opens IPv4 and IPv6 sockets, so it reaches the cluster's gateways
as any client does, and it authenticates as any client does.  The kernel refuses
it every other socket family, unix-domain sockets among them, which keeps it
away from credd and the ssh agent.  It refuses a multicast join and
`SO_REUSEPORT`.  `SO_REUSEADDR` succeeds and has no effect, so the command binds
no port that a process of the node already holds, and a server that sets the
option by habit still starts.  So the command receives none of the fabric's
datagrams, which carry every tenant's records.

WARNING: a confined TCP server that closed its clients' connections leaves
them in TIME_WAIT for up to a minute, and a restart within that minute fails
to bind the port, because the option has no effect.  Each failed start counts
toward `-maxrestart`.  The filter reads the option and not the socket type, so
it cannot allow the option for TCP alone.

The kernel also refuses the command a new namespace of any kind, an io_uring,
tracing, another process's memory, the kernel's key store, BPF and performance
counters.  The command runs in the pid namespace of its incarnation, so a signal
or a limit it aims at a pid reaches only its own processes, and a signal to
every process at once is refused.  So a confined userproc takes no `-detach`,
which would run it outside that namespace.

The topology bounds the size of a file the command writes (`jailfsizemb`).  Where
the command runs as a host user of its own, the topology also bounds that
user's processes (`jailnproc`).  Where it runs as the cluster's account, its
process count is unbounded, since a bound would count the cluster's own
processes.  No quota bounds the bytes its directory holds.

Where the node's supervisor runs as the host's root, as it does in a node's
container, the command also runs as a host user of its own, one per userproc
slot on the node.  Elsewhere it runs as the cluster's account, which owns the
instance directory and every file in it.  The kernel lets a file's owner change
the file's mode, owner and extended attributes without opening it, past the
rules above.  So where the command runs as the cluster's account, the jail
refuses it every such change, and a truncate by path.  The refusal covers the
command's own files as well, so `chmod +x` fails in its directory, and so does
a `pip install` that marks its scripts executable.

A confined command needs Linux with Landlock, kernel 5.13 or later with the
`landlock` security module enabled.  On a node without it, or in a container
whose seccomp profile refuses Landlock's calls, the command does not start, and
the userproc goes offline with the reason.

A node where the cloud metadata service answers a confined command's user runs
no confined or `byoj` userproc, because the service hands out the instance
role's credentials.  A supervisor that runs as the host's root writes the
nftables table `x2jail_<uid>`, named by the node's first slot user, which drops
what the node's userproc users send to 169.254.0.0/16 and to fd00:ec2::254, and
then asks the service as one of those users.  A supervisor that runs as the
cluster's account asks as itself.  A supervisor asks the address its `-imds`
names, or `X2IMDS` where the flag keeps its default (empty asks none and writes
no table, as every comptest sets it), and the supervisors it starts for the other nodes of its
host ask the same one.  Where the service answers, the incarnation
goes offline with the remedy: run the supervisor as root, or turn off the
instance's metadata endpoint.

WARNING: where the supervisor runs as the cluster's account, so does a confined
command.  It shares that account's uid with the node's processes, which the pid
namespace hides from it but the kernel's per-user counts do not.

### Bringing your own jail
<a href="#bringing-your-own-jail"></a>

A principal that already runs a container on the node's host can run its
userprocs inside it.  x2's `root` sets the principal's isolation to `byoj`,
followed by the container's runtime and name:

```bash
user alice -update -confine:byoj:podman:alicebox
```

The runtime is `podman` or `docker`, and a `byoj` with no container is refused.
The node then runs each of alice's `text`, `bin` and `pty` commands with
`podman exec` in `alicebox`, and the command's input and output travel through
it.  The container must exist, and the cluster's account must be able to reach
it with `podman exec` or `docker exec`.  The command runs as the container's
default user.

The bridge inspects the container before each command and runs the command under
the container id it read, so a container recreated under the same name runs
nothing.  It refuses a container that could reach the instance directory, the
host network or the node's processes:

- a privileged container, one that adds a capability, or one that maps a device;
- one that shares the host's pid, ipc or network namespace, or another
  container's (a podman pod member shares its pod's);
- one whose root is a host directory (`podman --rootfs`);
- one with a bind whose source, resolved through symlinks, is the instance
  directory, holds it, lies within it, or lies under `/proc`, `/sys` or `/dev`.
