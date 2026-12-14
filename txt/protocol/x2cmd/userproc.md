## userproc - Run a program on a user's behalf, and keep it running


### Syntax
<a href="#syntax"></a>
```usage
userproc: Run a program on a user's behalf, and keep it running
Usage: userproc [[-name:]<string>] [options]
    OPTION         TYPE    DFLT                   COMMENT
    -n                                            Show numeric output (default: human-readable)
    -ssim                                         Print raw ssim tuples instead of a table
    -help                                         Display help and exit; alias -h
    -u                                            Use unreliable channel (debugging)
    -count                                        Show line count
    -v                                            Verbose output
    [name]         string  "%"                    User process name; % alone lists all, -del and -stop take a narrower pattern
    -create                                       (action) Create the definition and run the child under it
    -update                                       (action) Apply the attributes given here to a standing definition
    -start                                        Set target state to start: run the child under this definition
    -stop                                         Set target state to stop: take the child away, keep the definition
    -kill                                         Set target state to stop, sending SIGKILL rather than SIGTERM
    -del                                          Forget the definition, taking its child with it
    -cmd           string  ""                     Shell command the child runs; -create only
    -out           string  ""                     Stream the child writes its output to
    -in            string  ""                     Input stream; append @<begin>.. to set where the child starts
    -user          string  ""                     Run as this principal; root may set any, else forced to the calling user
    -memlimitmb    int     0                      Limit in MB (10^6) on the child's private memory; 0 = unlimited
    -t             string  "text"                 Bridge type: native,text,bin,pty,native-api; -create only
    -parent        string  ""                     Attach point (bare proc, e.g. x2gw-0-1); empty = office picks the least loaded
    -session       string  "background"           Owning session: self, background, or a session key; its end kills the proc
    -maxrestart    int     0                      How many times to re-fork the child after an unexpected death; 0 = never
    -shmkb         int     2048                   Bridge ring size in kbytes
    -hbtimeout     int     0                      Ask heartbeats with this idle-drop deadline sec; 0 = no heartbeats
    -backpressure  string  ""                     Lag band A-B in records behind the live edge, where reads hold publishers
    -prio          string  ""                     Reader priority, normal or high
    -cut           string  ""                     Cut entry: run one child per position of its cut; -create only
    -ha            string  ""                     With -cut: hothot or hotwarm twins per position
    -lb            string  ""                     pernode: one child per node; with -cut, home: beside its input's appender
    -tmpl          string  ""                     Template of a child; set by the office
    -replica       string  ""                     Twin tag of a child; set by the office
    -state         string  ""                     State stream of a child; set by the office
    -confine       enum    x2_Confine_unconfined  Loosest isolation the child asks for; unconfined takes its user's; -create only (confined|byoj|unconfined)
    -resident                                     Office's own platform process; the topology ceiling does not bound it
    -detach                                       Run the child outside an incarnation, so its descendants may outlive it
```

### Description
<a href="#description"></a>

A user process is a program the cluster runs on a user's behalf and keeps running:
the definition says what to run and where its output goes, and the cluster starts
it, restarts it, and takes it away when told.

`-create` records the definition and starts the child under it.  `-start` and
`-stop` change the target state, so stopping takes the child away and keeps the
definition, and `-del` forgets the definition entirely.  `-create`, `-update`, `-del`, `-start`, `-stop` and `-kill`
answer once every live process that reads the command stream has applied the change,
so the next command, sent anywhere in the cluster, finds it done: a `-create` of a name
sent after its `-del` answered succeeds, and a `-del` sent after a `-create` answered
finds the definition.  A process whose heartbeat lapses (9 seconds) stops counting, so a
frozen node delays an answer by at most that long.  A change that does not apply
everywhere before the command's 30-second deadline fails the verb.  `-kill` stops a child with
SIGKILL rather than asking it to leave.  The list shows the caller's own definitions,
or every one to a caller with r on `/sys/cap/userproc`, because a definition
carries its command line.  To ask a child for a checkpoint, write
an `x2.SnapReqMsg` into its input ([userproc.md](/txt/x2/userproc.md#asking-for-a-checkpoint)).

`-in` names the stream that the child reads.  The child follows it from its end,
or from the window that an `@<range>` suffix names, as in `s@0..`.  The suffix
takes the range grammar of [x2read](/txt/exe/x2read/README.md).  `-out` names the
stream that the child writes.  A bridge child with no `-out` writes to
`/sys/log-0`, the node log, which root writes and root and the role `admin` read.
A child run as any other principal names `-out`, such as a stream in its home
directory; the create is refused otherwise, and the refusal names the remedy.  A
native-api child logs only to a stream that `-out` names.

`-memlimitmb` caps the child's private memory through RLIMIT_DATA.  Shared memory
lies outside the cap.  `-prio:high` gives the child's history reads priority
over a normal reader's.

A user process is also restarted when a failover cancels records it was
delivered: the cluster kills it and starts it again from its last checkpoint,
and the restart does not count against `-maxrestart`.  See [Restarting a reader
from its checkpoint](/txt/x2/data-safety.md#restarting-a-reader-from-its-checkpoint).

A child logs in with the credential its definition records, so it withholds what
that login's token withholds.  A create records the creator's login.  A login of the
definition's user commands it (`-start`, `-stop`, `-kill`, `-del`, `-update`) when its
token withholds no verb the definition's credential leaves, so a narrowed login commands
what it created; any other login needs `w` on `/sys/cap/userproc`.  An `-update`
records the editor's login when the editor is the definition's user or root's
login with nothing withheld, and judges every stream again when that changes the
verbs withheld; another editor, one holding `w` on `/sys/cap/userproc`, changes the
attributes and leaves the credential, so the child keeps its user's login.  When that token is revoked or
expires, the cluster stops the definition: the child goes, the target becomes
stop, no restart is spent, and an audit record `userproc_token_end` names the
token.  `-update` from the definition's user or root binds a live login's
credential, and `-start` runs the definition again.  A child runs on the token
its definition recorded when it started, so rotate a token by `-update` before
the old one dies: when it dies, the next child starts on the new token, and no
restart is spent.  A `-lb:pernode` template takes no `-update`, so its children,
those made for nodes admitted later included, copy the token of the template's
writer; when that token dies, recover with `-del` and `-create` from a live
login.

A user process attached to a named session ends when that session does, which is
how a set of children is given one lifetime.  Creating one requires create on
`/sys/cap/userproc`.

A native-api user process that must stay level with the live edge states a lag
band with `-backpressure:A-B`, both in records behind the edge.  Its reads then
hold the publishers of the streams it reads: their pubcredit is withheld once
its lag reaches A, until the reader catches up, so the publishers run at the
reader's pace.  Past B the claim is forfeited and the
`bp_forfeit` alarm is raised, and the process reads on as an ordinary reader.
`-backpressure:A` alone holds from A on with no forfeit bound.  A definition
with no band holds nobody, which is the default.  A band that does not read as
A or A-B, or whose B is not above A, is refused with the create.  The band is
stated at `-create` and moved with `-update`.

`-update` applies every attribute named beside it to a standing definition and
leaves the rest as the definition holds them.  The band, the attach point and
the restart budget take effect at once.  `-cmd` changes the command line the
child runs, and so do `-in` and `-out` in the adapter modes (bin, text, pty),
whose line names the streams: the supervisor then ends the running child and
starts one on the new line once the old one is reaped.  `-user`, `-memlimitmb`,
`-shmkb` and `-hbtimeout`, and `-in` and `-out` of a native-api definition, are
read when a child is forked, so the running child keeps what it started with and
the next one gets the edit; the answer names those in its `pending` field.  `-t` and `-session` are refused; change them
with `-del` and `-create`.  Only root may
change the principal a definition runs as, and a command naming both `-create`
and `-update` is refused, the two resolving the principal differently.

### Sample output
<a href="#sample-output"></a>
No sample is recorded for `userproc`.

### REST endpoint
<a href="#rest-endpoint"></a>
`userproc` is answered by every process matching `x2txn-%-0`, narrowed to the office node.

Every endpoint below takes these parameters, as URL query parameters:

| Field        | Type      | Default               | Comment |
| ------------ | --------- | --------------------- | ------- |
| name         | `string`  | "%"                   | User process name; % alone lists all, -del and -stop take a narrower pattern |
| create       | `bool`    |                       | (action) Create the definition and run the child under it |
| update       | `bool`    | false                 | (action) Apply the attributes given here to a standing definition |
| start        | `bool`    | false                 | Set target state to start: run the child under this definition |
| stop         | `bool`    | false                 | Set target state to stop: take the child away, keep the definition |
| kill         | `bool`    | false                 | Set target state to stop, sending SIGKILL rather than SIGTERM |
| del          | `bool`    | false                 | Forget the definition, taking its child with it |
| cmd          | `string`  | ""                    | Shell command the child runs; -create only |
| out          | `string`  | ""                    | Stream the child writes its output to |
| in           | `string`  | ""                    | Input stream; append @<begin>.. to set where the child starts |
| user         | `string`  | ""                    | Run as this principal; root may set any, else forced to the calling user |
| memlimitmb   | `u32`     | 0                     | Limit in MB (10^6) on the child's private memory; 0 = unlimited |
| t            | `string`  | "text"                | Bridge type: native,text,bin,pty,native-api; -create only |
| parent       | `string`  | ""                    | Attach point (bare proc, e.g. x2gw-0-1); empty = office picks the least loaded |
| session      | `string`  | "background"          | Owning session: self, background, or a session key; its end kills the proc |
| maxrestart   | `u32`     | 0                     | How many times to re-fork the child after an unexpected death; 0 = never |
| shmkb        | `u32`     | 2048                  | Bridge ring size in kbytes |
| hbtimeout    | `u32`     | 0                     | Ask heartbeats with this idle-drop deadline sec; 0 = no heartbeats |
| backpressure | `string`  | ""                    | Lag band A-B in records behind the live edge, where reads hold publishers |
| prio         | `string`  | ""                    | Reader priority, normal or high |
| cut          | `string`  | ""                    | Cut entry: run one child per position of its cut; -create only |
| ha           | `string`  | ""                    | With -cut: hothot or hotwarm twins per position |
| lb           | `string`  | ""                    | pernode: one child per node; with -cut, home: beside its input's appender |
| tmpl         | `string`  | ""                    | Template of a child; set by the office |
| replica      | `string`  | ""                    | Twin tag of a child; set by the office |
| state        | `string`  | ""                    | State stream of a child; set by the office |
| confine      | `Confine` | x2_Confine_unconfined | Loosest isolation the child asks for; unconfined takes its user's; -create only |
| resident     | `bool`    |                       | Office's own platform process; the topology ceiling does not bound it |
| detach       | `bool`    | false                 | Run the child outside an incarnation, so its descendants may outlive it |

#### GET /api/v1/userproc
<a href="#get-api-v1-userproc"></a>

Run a program on a user's behalf, and keep it running

```bash
curl -s -X GET http://<gateway>:<httpport>/api/v1/userproc
```

**Response** (`x2rest.Userproc`):

| Field        | Type     | Default | Comment |
| ------------ | -------- | ------- | ------- |
| from         | `string` |         | source process |
| name         | `string` |         | process name |
| mode         | `string` |         | spawn mode (native/bin/text/pty/native-api) |
| state        | `string` | ""      | current state: run, wait (a restart is due), or stop |
| target       | `string` | ""      | target state the supervisor reconciles against: start or stop |
| parent       | `string` | ""      | attach point (bare proc) |
| user         | `string` | ""      | principal the userproc runs as |
| session      | `string` | ""      | session that owns it; its end kills the proc |
| cwd          | `string` | ""      | namespace position it was created at |
| proc_id      | `string` |         | ams proc id |
| pid          | `string` |         | OS pid |
| cmd          | `string` |         | command line |
| maxrestart   | `u32`    | 0       | restart attempts allowed after an unexpected death; 0 = never |
| n_restart    | `u32`    | 0       | restart attempts spent over the life of this definition |
| backpressure | `string` | ""      | lag band this definition claims: publishers hold from A, the claim is forfeited at B |
| pending      | `string` | ""      | attributes this update recorded that take effect at the child's next start |
| confine      | `string` | ""      | Isolation the child runs under: the strictest of its own, its user's and the topo's |
| adopt_error  | `string` |         | Why the last start on the attach point's node failed; empty once one starts |
| serve        | `bool`   | false   | The running incarnation serves: it processes input, or as a warm standby stands ready to |
