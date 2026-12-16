## X2 Access Control
<a href="#x2-access-control"></a>

X2 enforces access via per-path ACL rows.  The path table is the
single namespace for streams, directories, and links; every check
walks that tree from root to leaf and accumulates a permission bitmask
for the calling user.

### Concepts
<a href="#concepts"></a>

- **Principal** — a user (`alice`, `bob`, `root`, `anon`) or a role
  (`all`, `admin`, `auditor`).  Users gain a role via an `x2db.userrole`
  row.  The role `all` is special: every user is implicitly a member
  even without an explicit `userrole` row.  See *universal `all`* below.

- **Path** — an entry in the `x2db.path` table.  Four kinds:
  - `dir`     — container; may have children.
  - `stream`  — terminal data stream.
  - `link`    — pointer to another path (for `/topic` aliases).
  - `cap`     — capability target; backs no stream and has no children,
                existing only as an ACL target for command gating
                (see *Command capabilities*).

  Every path may carry a `comment`, shown by `ls` in a trailing column.

- **Owner** — the principal that administers a path's ACL rows.  Stamped
  at creation with the principal that created the entry, shown by `ls -l`
  in its own column, and changed with `acl <path> -update -owner:<principal>`.
  See *[Ownership](#ownership)*.

- **Sticky** — said of a directory in which an entry may be removed only
  by the principal who administers that entry.  A property of the
  directory rather than of a grantee, changed with
  `acl <dir> -update -sticky:<Y/N>`.  See *[The sticky bit](#the-sticky-bit)*.

- **Permission bits** — `r` (read = 1), `w` (write = 2), `c` (create = 4).
  `c` is authority over which names are in a directory: it gates both
  adding one (`path -create`) and taking one out (`path -del`).  It
  is independent of `w`, because publishing into existing streams is
  often allowed where changing the set of paths is not.  In a sticky
  directory `c` still admits every name the caller adds, and the names it
  may take out are its own.

  A **link** is a name standing for a stream, so pointing it elsewhere
  changes what that name means.  That is a change to the directory's set
  of names, so repointing an entry is gated exactly as adding or removing
  one is: `c` at the parent, and in a sticky directory the entry's own
  administrator.  The walk below follows a link before it starts, so the
  perm reported *at* a link is the target's -- which is why `w` there
  gates nothing about the entry itself.

### ACL row format
<a href="#acl-row-format"></a>

The ACL table is `x2db.acl`, and its pkey is `<path>,<principal>`.  A principal
holds at most one rule on a path, and that rule's perm string carries every
grant and deny the principal gets there.  Layout:

```ssim
x2db.acl  acl:<path>,<principal>  perm:<perm-string>  comment:<text>
```

The `perm` field is a sequence of `[+-][rwc]+` tokens.  Each `+` or
`-` switches sign for the chars that follow; missing initial sign is
treated as `+`.  Examples:

| perm     | grant | deny |
| -------- | ----- | ---- |
| `+rw`    | rw    | — |
| `-r`     | —     | r |
| `-r+w`   | w     | r |
| `+r-c+w` | rw    | c |
| `-rwc`   | —     | rwc |

A row names a path and a verb, or a *key address* of a stream and a verb.  A
stream that holds keyed records -- a key-value store, a compacted topic, the
command stream whose records are the cluster's tables -- has a key space, and
an address `<stream>[<prefix>]` names the keys of it that begin with `<prefix>`.
The pkey is then `<stream>[<prefix>],<principal>`, quoted because it holds a
bracket:

```ssim
x2db.acl  acl:"/sys/cmd[x2db.token:],all"  perm:-r  comment:<text>
```

The walk to a key applies the rules on the stream and then the rules on its key
addresses, shortest prefix first, so a rule on a longer prefix overrides the
one above it for the keys it covers.  The empty prefix, `<stream>[]`, speaks for
every key.

What this separates is the log from the keys it carries.  A grant at a key
address reaches the reads that name a key: a key lookup, a key's history, an ssim
watch, and the `config` mirror of the command stream.  At an index declared
`-keylen`, the gateway judges such a read at the key cut to the index's width,
since the answer is for that key: at width 3, a read of `/hosts[nyc-web01]`
answers with every `nyc` host's record and takes a grant that covers
`/hosts[nyc]`.  `acl` refuses a key address longer than that width, since no key the
index holds could reach it.  A dense index names an id in decimal, and the
gateway judges every id in that form, whether a reader named it or a record
carries it; a key that is no id in decimal names no entry.  A range of a dense
index is admitted at `<stream>[]`, since its ids sort by number and share no
text prefix, and is judged record by record when a rule lies under it.  A rule on
a dense index names exactly the id it spells: `/s[5]` covers id 5 and not 50, and
`acl` refuses `/s[007]` or `/s[abc]`, which name no id.  A rule stores no `%`: a
rule's key already covers the keys that start with it on any other index, so
`acl` refuses `/s[5%]` whatever index the stream has, and `/s[%]` reads as `/s[]`.
A keyed index declared after a rule judges the rule the same way: `index -create`
is refused, naming the rule, while a rule on the stream's key addresses would
meet none of the index's keys, so the order of the rule and the index makes no
difference.  A read of positions and an index-record query of many ids serve
records by position or id, so the gateway judges both at the stream itself,
and then leaves out each record whose own key a rule denies the reader.  The
shipped rules use exactly that shape on the command stream, denying `r` on
`/sys/cmd` and granting it at `/sys/cmd[]`, so an ordinary principal reads the
cluster's tables and not the log, which root and `ui` read.

An ssim watch judges an insert or a replace once the row has landed, and a
delete while the row still stands, so the delete of an entry's path row reaches
every watcher who saw the entry, through a grant on the entry itself too.  The
entry's own rules go with its path row, and each is judged at its own key while
it still stands, so a watcher who read a rule is told its delete, under a key rule
on either table.  A key read or follow judges each
record as it serves it, against the rules as they stand then.

A key range read is judged at the key address of the longest prefix its two
bounds share: `stream[p%]` takes `r` at `stream[p]`, and a range whose keys share
nothing takes `r` at `stream[]`.  A rule on a longer key address under that
prefix can deny some keys of the range, and on the command stream so can a row of
the path or link table, which the caller reads only where it sees the path the
row names.  The gateway then judges each record of the answer at its own key and
passes over the ones the caller may not read.  A page of the read ends with the
key the next page resumes at, and that key is always one the caller may read,
or one placed by the last key it was given: the key just past it going forward,
and that key itself in reverse.  A range under no rule of its own
costs one judgment per page, whatever its size.

A key a caller may not read answers as a key that is not there answers, so
nothing about the key space leaks.

### Evaluation
<a href="#evaluation"></a>

The evaluation walks from the root to the leaf along the path's
ancestors.  At each level:

1. Accumulate `(grant, deny)` from every ACL row at that level whose
   principal is a role of the user, through a userrole or because the
   principal is `all`.  Apply it as
   `bits = (bits | grant) & ~(deny & ~grant)`:
   - OR the roles' grant into the running mask.
   - Clear any bit the roles deny, unless a role at the same level also
     grants that bit.
2. Apply the user's own row at that level the same way, after the roles.
   The user's own deny clears a bit that a role grants.

A row that names one principal is a decision about that principal, so it
outranks a row about a group the principal belongs to.  Narrowing `anon`
shows why this matters.  Every user is in `all`, and `/public,all` grants
`rwc`.  The row `/public,anon -wc` takes write and create back from `anon`
alone, and `anon` keeps the read.

The result is the user's effective `rwc` bitmask at the leaf, shown as
`rwc`, `rw`, `r`, `c` and so on.

`acl <path> -eval` breaks the effective perm down by principal.  It does
the same walk for one principal at a time, and matches only the rows whose
`principal` literally equals that principal, with no userrole expansion and
no `all` short-circuit.

### NATS subjects
<a href="#nats-subjects"></a>

A NATS subject is a name, and a dot in it is a path separator: `orders.eu.filled`
names the path `/orders/eu/filled`.  When the path tree holds an entry at or
above that path other than the root, the subject is governed by the tree: the
rows on the path and its ancestors decide what a principal may do with the
subject, whether a stream stands at the path (its records then live there) or
not (a publish is then delivered to the subscribers of the moment and stored
nowhere).  A subject with no such ancestor, `svc.q` on a tree with no `/svc`,
is open to every client, as a subject nobody configured is on nats-server.

The bits map onto the NATS verbs:

| bit  | NATS |
| ---- | ---- |
| `+r` | SUB the subject, or a pattern that reaches it; a record of the subject delivered through a JetStream stream or a queue group, or read by `STREAM.MSG.GET` and `DIRECT.GET`; on a JetStream stream's path, see, list and read the stream, and make, remove, pull from or ack a consumer of it |
| `+w` | PUB to the subject, including a publish a JetStream stream captures, and name it as a push consumer's `deliver_subject`; on a JetStream stream's path, update or purge it, and make, remove, pull from or ack a consumer of an `interest` or `workqueue` stream, whose acks remove records |
| `+c` | on `/nats/stream`: make a JetStream stream (`STREAM.CREATE`), whose entry and subject streams the maker then owns, and remove one (`STREAM.DELETE`) as `path -del -r` removes its entry and every entry below it, so a sticky `/nats/stream` leaves the removal to the maker; the records go with the entries, and a stream made again under the name gets a fresh entry |

Nothing is made for a subject: a stream at its path exists because an
operator, another protocol or a JetStream stream made it.  A reply inbox lies
in its principal's namespace, `_INBOX.<tag>.<id>`, and the ACL judges that
subject.  A record in a namespace reaches its principal alone, and no
JetStream stream captures one.  The clients of one principal share its
namespace, anonymous clients included, so a client whose replies others must
not read logs in as a principal of its own.

To govern a subtree, create its directory and write its rows:

```bash
path /orders -create
acl /orders -addperm:all:-rwc          nobody by default
acl /orders -addperm:billing:+rw       billing publishes and subscribes to orders.>
acl /orders/eu -addperm:eu-team:+r     eu-team subscribes to orders.eu.>
```

The boundary of a grant is a directory, so put the token that varies last:
`orders.eu.<id>` grants per region, `orders.<id>.eu` cannot, since `/orders/<id>`
is a level a grant would have to name one id at a time.  A wildcard in the
middle of a permission, `orders.*.eu` in nats-server's terms, has no row here.

A wildcard SUB is judged per stream it reaches: `orders.>` is refused when every
stream under `/orders` is denied, and otherwise delivers the streams the
principal may read.  A JetStream stream is judged on its own path under
`/nats/stream`, and each record it delivers is judged on the record's subject
besides, so a stream capturing `orders.>` hands a consumer only the orders its
user may read.  A stream the caller may not read answers as absent, and a
record its consumer may not read is passed over and stays for the consumers
that may.  Making the stream asks `+c` on `/nats/stream` and `+r` on every
governed path its masks can match, wherever the wildcard stands: `orders.>`
asks `/orders`, and `*.eu` or `>` asks every governed path, so a principal
captures only what it may read.  A mirror serves its origin's records, so
reading it asks `+r` on the origin too.  A source copies only while the
principal that set it may read the origin.  A subject with no directory above it is open; to close a
family of them, make the directory and deny it, then grant back per principal:

```bash
path /svc -create -t:dir
acl /svc -addperm:all:-rw
acl /svc -addperm:svc:+rw
```

### Ownership
<a href="#ownership"></a>

A cluster hosts a tenant.  The operator creates `/public/acme` and the
streams under it, and now wants acme's own administrator to decide who
reads and writes them — without making that person root.  There is no
way to express it with permission bits alone.  The bits say who may
read, write and create; they do not say who decides that.  With no
answer to the second question the only principal who can change an ACL
row is one who may write `/sys/cmd`, which is root, so the operator
stays in the loop for every rule the tenant ever wants.

Every access-control system that supports delegation carries a second
axis for that second question — POSIX has the file owner, NFSv4 has
`WRITE_ACL`, Windows has `WRITE_DAC`.  X2 carries the first axis only,
which is exactly why only root can delegate.  What is missing is not a
fourth permission bit; it is the owner.

So each path has an **owner**: the principal that administers that
path's ACL rows.  An entry is owned by whoever created it, and it is
handed over with

```bash
acl /public/acme -update -owner:acme-admin
```

which root may do for any principal.  An owner that is not root may hand
an entry only to a role it belongs to, other than `all`: a handover to
another user would charge that user's stream cap without asking.  A user with a
stream cap hands no stream to a role: a role carries no cap, so the user would
then make another stream in its place.  A JetStream stream's entry
`/nats/stream/<NAME>` carries along the entries below it that its owner owns: the
gateway makes one stream there per subject for the entry's owner, and those streams
move to the new owner and its stream cap.  A login
administers an entry when its user is the owner and its token withholds no
verb: a rule can grant any verb, so a login with an `rw` token would otherwise
grant itself `+c`.  Root's login with a narrowed token is held to the same bound.
A login is always a user, so an entry owned by a role has no administrator but
root: only root edits its rules or hands it on.  A shared principal such as `anon` administers no
entry, since every unauthenticated caller speaks as it; in a sticky directory it still
removes and repoints the names it made, so an anonymous cut publisher moves its own cut.

An entry `anon` makes is owned by `anon` and counts against anon's
stream cap, and only root administers it: every unauthenticated session
speaks as `anon`, so an ACL or owner edit as `anon` would be any
stranger's.

**Ownership grants authority over the policy, not access to the data.**
Owning a stream confers no `r`, `w` or `c` on it: the owner's own
permissions come from the ACL walk like everyone else's, and holding
the entry only lets them change what the ACL says — including granting
themselves a bit, in a row anyone with `+r` on the path can see.

This is the POSIX rule, not a departure from it.  A file whose mode is
`000` is unreadable by its own owner, and its owner may still `chmod`
it: the mode decides access, and ownership decides who may change the
mode.  X2 reads the same way with the ACL in place of the mode.

The separation keeps one evaluator: every authorization decision still
comes from the one root→leaf walk.  It also makes a handover auditable
rather than silent, since an owner who wants access has to write down
that they took it.

Ownership does not inherit.  It is stamped per entry at creation, as in
unix, so a directory's owner has no authority over the entries inside
it as such.  Their authority over the directory's *name set* is the
separate `+c` bit, which is what lets them add and remove entries
there.

Editing a rule is the same command:

```bash
acl /public/acme/orders -addperm:bob:+rw   grant bob read and write
acl /public/acme/orders -delperm:bob       say nothing about bob
acl /public/acme/% -addperm:bob:+r         every entry under acme
```

There is one row per (path, principal), so setting a permission twice
replaces the row rather than adding a second one beside it that
disagrees, and `-delperm` is the one verb that takes a rule away.  Every
editing mode is authorized by ownership, never by a permission bit — a
bit would be circular, since whoever could change the policy could first
grant themselves the bit that lets them change the policy.

One refused path fails the whole command and nothing is written: the
paths come from a pattern, so a caller who names a subtree reads one
status for it, and an edit that quietly applied to the entries the
caller happened to own would leave the subtree half under the new rule.

### The sticky bit
<a href="#the-sticky-bit"></a>

`/public` grants `+rwc` to `all`, which is how any user comes to publish
a stream and alias it there.  The create bit is authority over which
names are in a directory, and adding a name and taking one out are the
same authority ([path.md](/txt/x2/path.md#removing-an-entry)).  So alice
publishes `/public/alice_link`, and bob — holding the same `+rwc` — may
remove it.  Nothing in the ACL tells the two acts apart.

The rule that is wanted, "add names, and take back only your own", is not
a permission bit.  A bit is granted to a principal and says nothing about
the entry it is exercised on, while this rule is about the relation
between a caller and one particular entry: who put it there.  Entries
carry an owner, so the relation can be read off the row.  What is left is
to say where the rule applies, and that has to be said on the directory:
it constrains every principal holding the create verb there and grants
nothing to anyone, so there is no grantee to attach it to.

Unix calls this the sticky bit, and X2 spells it the same way.
`x2db.Pathdir.sticky` is a bool on the directory's `x2db.pathdir` row.  A
directory with no row is sticky when the principal `all` holds `c` there,
by its own grant or an inherited one: a directory where every principal
creates is the case the bit exists for, so the grant sets it.  A row that
says `N` clears it.  Where the bit holds, an entry
is removed only by the principal who administers it — the entry's owner,
the directory's owner, or root — and everyone else's `+c` still admits
every name they add:

```bash
acl /public -update -sticky:Y   an entry there goes only when its owner says so
acl /public -update -sticky:N   the create verb alone decides again, whoever holds it
```

The bit is set by the directory's owner, like every other policy edit,
and leaving `-sticky` out says nothing about stickiness — an `-owner`
edit on a sticky directory does not clear it.  `/public`, `/cut`, `/topic`
and `/tty` carry the row in the seeded namespace.  `/nats`, `/nats/stream`, the
directories that the gateway makes there and every other directory with no row
below a grant of `c` to `all` are sticky by that grant.  Below a JetStream stream's entry
`/nats/stream/<NAME>`, a root-owned entry, which a gateway older than the anchor owner's mints
made, also goes when the holder of `/nats/stream/<NAME>` removes it.  `/cut/nats` denies `c`
to `all`, so only the gateway, as root, makes consumer cut entries there.

Only a directory can be sticky.  Nothing is removed *from* a stream, a
link or a cap path, so the bit there would say nothing, and `acl` refuses
it rather than record a bit no walk would read.  A row's stickiness does
not inherit: a directory inside a sticky directory is sticky only if its own
row says so or, with no row, `all` holds `c` on it.

`/cut` is the other seeded directory that carries the bit, and it carries
it for the same reason `/public` does. Anyone may create a cut there, and
moving or removing a cut releases the history it was holding, so the
create right has to be open while the remove right stays with whoever owns
the individual entry.

`/var` holds the platform's per-object storage, one subdirectory per
feature: `/var/kafkatxn/<id>` keeps a Kafka transactional id's state.  The
seeded row `/var,all -rwc` gives no login a verb there, and the gateway,
acting as root, makes and writes the entries.  An entry is an ordinary
stream: it closes when idle, and root removes it.  `/sys` is the place for
the platform's control streams, which stay open for good and which nobody
removes.  An upgraded cluster gets `/var,all -rwc` from x2txn as it gets the
denies of `/sys`, once `/var` exists.

A directory may also be **per-principal**: `x2db.Pathdir.perprincipal` on
its `x2db.pathdir` row says that the child named X, and everything below
it, is made only by principal X or by root.  `/tty` carries it, so
`/tty/alice` and the pages under it are alice's alone to create, and no
other principal can make a page that another user's pairing would trust.
`acl <dir> -update -perprincipal:Y` sets the bit and `:N` clears it.  A
cluster created before its genesis set the bit on `/tty` keeps that genesis,
so set it there as root (txt/x2sdk/guides/deploy-ssh.md).

`ls` reads the bit as a trailing `t` in the flags column, in the last
place of the mode where unix writes it:

```bash
from       flags  path     target  owner  comment
x2txn-0-0  drwct  /public          root
```

The characters before it are the caller's own effective `rwc`, so they
differ from session to session; the `t` is a fact about the directory and
reads the same to everyone.

### Special principals
<a href="#special-principals"></a>

- **`root`** — bypasses the ACL walk at the gateway and at the office
  alike.  A login as `root` holds every verb on every path before any ACL
  row is consulted, and a root token narrows that only by the verbs it
  withholds.  An ACL row naming `root` changes nothing root's login holds,
  so a path fences off every principal but root.

- **`all`** — universal membership.  A row whose principal is `all`
  applies to every user, regardless of whether the user has an
  `<user>/all` userrole entry.  This is what makes the
  "reset permissions" pattern safe: `acl:/sys/secret,all perm:-rwc`
  denies every user (not only those who happen to be
  `userrole:.../all` members), and root keeps every verb there.

### Command capabilities
<a href="#command-capabilities"></a>

Some commands act on resources that have no path of their own — a
userproc, a connection, the trace subsystem.  To bring these under the
same ACL walk as everything else, each such command checks an *implicit*
path under `/sys/cap`: a `pathtype:cap` entry that backs no stream and
holds no children, existing only as an ACL target.  The `rwc` bits on a
cap path are reused as the command's verbs:

- `c` — create / spawn a new instance (`userproc -create`).
- `w` — mutate or destroy instances the caller does not own
  (`conn -kill`, `userproc -del`, `trace` enable/disable,
  `txn` cache tuning, managing another user's tokens).
- `r` — list the capability in `ls`; it grants no
  privileged action on its own.

A handler admits an operation when any of these holds: the caller is
`root`; the caller owns the target (you may always kill your own
connection or your own userproc); or the caller's effective perm on the
cap path includes the needed verb.

The catalog is a table, so `ls /sys/cap` prints the full set: every cap
path beside the comment that says what it gates.  The ones this document refers to:

| path                | verb        | gates |
| ------------------- | ----------- | ----- |
| `/sys/cap/userproc` | `c` / `w`   | spawn a userproc / command another principal's userproc |
| `/sys/cap/conn`     | `r` `c` `w` | list any connection / create a named session / kill any connection or session |
| `/sys/cap/trace`    | `w`         | change tracing (enable/disable/filters/limits) |
| `/sys/cap/cache`    | `w`         | trim / clear / resize a node's message cache |
| `/sys/cap/token`    | `w`         | create / revoke tokens for another principal |
| `/sys/cap/user`     | `c` / `w`   | create a user or role / modify another user |
| `/sys/cap/part`     | `w`         | configure a partition with `part` |
| `/sys/cap/cmt`      | `w`         | force a snapshot of the partitions selected |

`/sys/cap` itself grants `all` the read bit, so any user can `ls
/sys/cap` and read each cap's comment — the list is self-describing —
while the `w` / `c` bits are granted narrowly.  Commands that *do* own a
real path keep gating on it directly: `path -create` checks
`c` on the parent directory.  A synthetic cap is introduced only where no
real path exists.

Capabilities are not a second mechanism.  A cap path is an ordinary path,
a cap grant is an ordinary `x2db.acl` row, and the check is the ordinary
root→leaf walk.  Because the set of grants is just ACL data, the only way
to widen anyone's capabilities is to publish an `x2db.acl` row to
`/sys/cmd`, which itself requires write access to `/sys/cmd` — held by
`root` alone.  Lock that down and the capability set is tamper-proof.

### Users and roles
<a href="#users-and-roles"></a>

The identity tables have their own commands.  `user` lists `x2db.user`
and administers a row of it; `role` lists `x2db.role` and creates one.
Neither reads or writes the rule table, which is what `acl` is for.

```bash
user                            list every user
user -whoami                    the caller's own row
user <u> -create                create <u> with a home directory
user <u> -create -maxstream:<n>        create <u> already capped at <n> streams
user <u> -update -homedir:<path>       move the home directory
user <u> -update -maxstream:<n>        cap the streams <u> may own (0 = unlimited)
user <u> -update -maxuserproc:<n>      cap the userprocs <u> may hold (0 = unlimited)
user <u> -update -maxshmmb:<n>         cap the shm MB <u> costs one attach point
user <u> -addrole:<r>           join <u> to role <r>
user <u> -delrole:<r>           remove <u> from role <r>
role                            list every role
role <r> -create                create role <r>
```

The positional argument is a filter, so an action applies to every user
it selects — `user %-test -delrole:admin` retires a role across a set.
Creating an identity needs `c` on `/sys/cap/user`, and modifying a user
other than the caller needs `w` there; a caller reaches their own row, so
`user -update -homedir` and `passwd` need no administrator.  The `anon`
row is the exception: every unauthenticated session speaks as it, so it is
nobody's own row and reaching it takes `w` like any other user's.

One invocation applies everything it carries, and an attribute rides
either verb.  `user u -create -maxstream:5` creates u and caps it at five
streams in the same breath, while `user u -update -maxstream:5` caps a u
that already exists.  An attribute is a noun, so it names what a verb
writes rather than writing anything itself, and one given with neither
verb beside it is refused by name — the answer would otherwise be the
plain listing, which reads the same whether the cap landed or not.  A
role named at creation is checked before the user is made, so `user u
-create -addrole:nosuchrole` answers `no such role: nosuchrole` and
leaves no u behind.

The four caps are the exception, and `w` on `/sys/cap/user` is needed for
them on every row — the caller's own, and the row a `-create` is about to
make.  A cap is an allowance an
operator granted rather than an attribute the user holds of their own, and
each of them reads zero as unlimited.  A principal free to write its own
row would set all four to zero and then spend the node's streams and
shared memory until every tenant beside it degrades.  A refused
invocation writes nothing at all, so a command that carries a home
directory and a cap together is refused whole, and the refusal names the
cap it refused.

**The home directory.**  `user <u> -create` writes the principal row
(taking the next unused id), the user row, the home directory path owned
by `<u>`, and three ACL rows on that directory.  The three rows are what
confine the user, and the count follows from the evaluator.  A home
directory with no rule of its own inherits the root grant's read bit and
is no more private than `/public`, so the home has to deny `all` what it
inherits.  That denial reaches every principal — the owner and `root`
included, since `all` matches universally — so both are granted back.  All
three rows sit on the home directory itself.  Within one level the
principal's own grant outranks a deny to `all`, while across levels the deny
nearer the leaf wins.

Placing the denial one level up, on `/home`, reads the same and behaves
differently.  A path selection walks down from the root and prunes what it
cannot see, so it would stop at a `/home` that denies before reaching the
home directory that grants, and the owner could not list their own
directory.  `/home` therefore denies only `w` and `c`: nobody adds to it,
and the read bit stays so a user can descend through it.  `/home` is also
sticky, so a user cannot take another user's home out of it.

Because the home directory is owned by its user in the sense *Ownership*
above gives the word, the user administers its rules and can share their
home without an administrator: `acl /home/alice -addperm:bob:+r` is alice's
to make.

The upshot is that confinement needs no enforcement mechanism of its own.
A user with no rule outside their home has no permission outside it, and
strict visibility already omits zero-perm paths from every listing.  What
opens the tree up is the seeded root grant `acl:,all perm:+r`;
a deployment that wants tenants fully segregated removes that row, which
is a change to data rather than to code.

An open of a path the caller may not see is refused `Unauthorized`, and so
is an open of a name under an entry the caller may not see: what stops the
caller on the way to the path is the permission, whether or not the name
past it exists.  So `read /hidden/kid` and `read /hidden/nope` answer alike
under a hidden directory.  Only a name absent under entries the caller may
see, or a link the caller sees that reaches nothing, answers `Bad stream
name`.

**The stream cap.**  `x2db.user.maxstream` bounds the streams a user may
own, counted over the entries whose owner they are — so it bounds what the
user answers for rather than what sits under their home, and a user with
create permission on a shared directory cannot spend more of the cluster
there than their own home would have allowed.  Zero means unlimited, and
`user` reports the current count as `nstream`.

A user comes to own a stream three ways, and each checks the cap.
`path -create` checks it as the cluster records the create, so two creates
in flight together never overshoot the cap.  A create that makes several
streams at once (the `:N` topic macro) asks about all of them, so the cap is
never overshot by admitting a batch one stream at a time.
`acl -update -owner` checks it against the recipient, because a handover is the
other way to become accountable for a stream — without that check a user
at their limit could hand the streams to somebody else and be under it
again, leaving the recipient carrying a count they never asked for.
A publish to a new subject of a JetStream stream mints a subject stream
below the stream's anchor, owned by the anchor's owner and charged to that
owner's cap, whoever publishes; at the cap the publisher hears
`stream cap reached` with the owner.

### Roles (RBAC)
<a href="#roles-rbac-"></a>

A role is just a principal that users join via `x2db.userrole`.  Granting
a capability to a role, and the role to a user, *is* role-based access
control — there is no separate construct.  The seeded `admin` role holds
`+rwc` on `/sys/cap`, so any `admin` member wields every capability;
narrower operational roles are expressed the same way — e.g. a
`procadmin` role granted `+wc` on `/sys/cap/userproc` and nothing else.
Per-user grants, such as `bench` with `+w` on `/sys/cap/cache`, and per-role
grants compose through the same accumulation rules as any other ACL.  The
capability rows a release ships grant nothing to a named person, so an
operator reaches every capability through the `admin` role.

### Storage is root's
<a href="#storage-is-root-s"></a>

A partition holds the records of every stream embedded in it, interleaved in
one order.  Reading a partition therefore returns the contents of streams named
nowhere in the request, and the permissions those streams declare are never
consulted -- the walk answered about the partition.  Which streams a partition
holds is decided by placement rather than by whoever wrote the ACLs, and a
stream created later lands wherever the platform puts it.  So a partition read
reaches whichever streams are embedded there, and the set is one no grant can
name.

A partition is consequently storage rather than a stream, and root reads it as
root reads a disk.  The gateway refuses a non-root open of a partition whatever
the ACL table says, so what the ACL on `/sys/txn` decides is who may look, never
who may read.  The seeded row grants `all` the
read bit and denies the rest, so every principal lists the partitions with
their message counts and sizes -- `ls -l /sys/txn` is how anyone
finds out how many messages the cluster holds -- and root alone holds the
records behind those counts.

One consequence for anyone reading a cluster: the tools that display what a
partition holds -- the `Partitions` tile in x2ui among them -- answer only to
an operator signed in as root, while the listing answers to anyone.

Partition metadata answers two different questions.  A report -- the
positions and lags that `part` and `cmt` print -- consults no ACL, and any
principal may ask for it.  A configuration edit takes the write verb on
`/sys/cap/part`, and forcing a snapshot with `cmt -part -flush` takes it on
`/sys/cap/cmt`, so changing where a partition runs, who stores it or how long
it retains is an operator's act.

### Naming an entry, and entering it
<a href="#naming-an-entry-and-entering-it"></a>

`ls` and `stream` both enumerate the path table, and they ask two different
questions of it.

`stream %` asks which paths the caller may act on, and the answer is every
path where the caller's effective perm is not zero, and every closed directory
on the walk to an entry below it that the caller holds a verb on, as `ls` below
lists it: a path the caller holds nothing on and reaches no such entry through is omitted,
the row and not merely its data.  A wildcard descent applies the same test at
every level, so a subtree the caller cannot enter is never walked.

`ls` asks which entries a directory holds, which is a weaker question.  A name
is what a directory is made of, so a caller who may read one learns every name
in it — `/sys/cap` grants `all:+r`, and an anonymous session therefore names
`/sys/cap/metric` without holding anything on it.  A directory the caller holds
nothing on is still seen when the caller sees an entry below it, and lists the
entries on the way to it alone: genesis denies `all` read on `/sys` and grants it
back on `/sys/alarm`, `/sys/cap`, `/sys/schema` and `/sys/txn`, so an anonymous
session lists `/sys`, makes it the cwd, and names only the entries it sees.  A
grant on `/home/bob/proj/data` under a closed `/home/bob` shows `bob`, then
`proj`, then `data`, to `cd` and `ls` alike.  A name that no entry holds is seen
only in a directory the caller reads, the one whose listing would name it; any
other answers as refused, whether an entry holds it or not, so `cd /sys/req` and
`cd /sys/nosuch` give one answer, and a name under a removed directory stays
hidden in every listing.  A subscription or a watch that waits for a name before
its entry exists is judged at the nearest entry above it, whose perm the entry
will inherit: NATS `SUB public.qi.>` is served while `/public/qi` is absent.  Going inside
stays the entry's own rules to allow, and so does describing it: the listing
carries the name, the type and the caller's own perms, while the owner, the
comment, the link target, the size and the message count are read through the
entry and are blank for a caller who may not.  The same right lists what a cut
entry holds (`ls <entry>/`, refused without it), prints the cut column of a hold
row, and passes the link's row of `/sys/cmd`.  A row of `/sys/cmd` reaches a
reader who sees every entry it names: an open's row names the stream and the
link or group the open came through.

Hiding a name buys nothing.  A directory answers "that name is taken" to
anyone who may create in it, so a hidden entry is found by trying to make one,
and a sticky directory hands the create verb to everybody by design.  What the
hiding costs is a reader who cannot tell an entry they may not read from one
that is not there.

### Path-name restrictions
<a href="#path-name-restrictions"></a>

`path -create` rejects
paths containing any of `% @ : [ ,` or a control byte.  The `%` is the wildcard, `@` separates a
stream from its position, `:` separates ssim attributes and a stream from its
index, `[` opens an address's key part, and `,` separates the address from the
principal in an ACL pkey.  A control byte prints as no text, and a newline would
start a second line of any command line that carries the name.

### Identity of a command
<a href="#identity-of-a-command"></a>

A native connection speaks as the identity it was accepted with, which is
`anon` over a plain socket, until it logs in.  A login, a `UGAuthMsg` carrying
alice's token, makes alice the principal of every later command on that
connection, and the ACL rules judge each command as alice's.

An HTTP request logs in on every request, from its
`Authorization: Bearer <token>` header.  A request with no header runs as the
principal its mTLS certificate names, or as `anon`, so a bearer proved on an
earlier request over the same socket carries no identity into the next one.

The `/api/v1/stream/<name>` direct path judges the caller by the same walk as
the command path, with the verb the request performs: a POST needs write and a
GET needs read, so a principal granted `r` reads the stream and is refused a
publish to it.  The other protocol front ends, Kafka, MQTT, NATS and RESP, judge
the caller with the verb their own operation performs.  The RESP key-value
commands are judged on the caller's keyed stream: the user's `kvstream`
(`user -update -kvstream:<path>`), else `/public/imdb`.  The setting grants
nothing: each GET, SET and DEL checks the verb on that stream.

### Caveats
<a href="#caveats"></a>

- **No list-vs-read distinction.**  Visibility is read/write/create
  only.  Some workloads want a separate `describe`-level perm
  ("you can see the path exists, but not its contents") — the
  current encoding can't express it.

- **No per-entry override of the sticky rule.**  A sticky directory
  names one class of remover, the entry's administrator, and there is
  no way to widen it for one entry — a shared alias that any member of
  a role should be able to retire has to live in a directory that is
  not sticky.  Widening it would need a fourth bit meaning "remove",
  granted per entry, and the walk would then have to stop following
  links to evaluate it ([The sticky bit](#the-sticky-bit)).

- **A rule takes effect at each gateway when that gateway applies it.**
  The office writes a rule change to `/sys/cmd`, and each gateway judges
  a read by the rules it has applied.  A record that a writer publishes
  after the change can reach a reader through a gateway that applies the
  change later, under the rules before it.  To restrict a new stream from
  its first record, put the rule on its directory before `path -create`:
  the walk reads every ancestor, so the stream's first record is judged
  under it.
