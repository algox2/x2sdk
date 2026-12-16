## Securing a cluster
<a href="#securing-a-cluster"></a>
A gateway judges every request by two things: the principal that made it and
the rules on the path it names.  A principal is a user, such as `alice`, or a
role that users join.  A rule is a row of ssimfile:x2db.acl.  It grants or
denies read (`r`), write (`w`) and create (`c`) on one path to one principal.
This guide covers what a new cluster allows, and then how to fence off a
team's directories and streams, users and roles.  The rules themselves are in
[Security](/txt/x2/security.md), [Authentication](/txt/x2/auth.md) and
[Access control](/txt/x2/acl.md).  Each step below links the part it uses.

Run each `x2cli` block as root (`x2cli -r`) unless the step names another user.
The deploy prints the line that reaches each node
([Deploy the cluster](/txt/x2sdk/guides/deploy-ssh.md#deploy-the-cluster) on the ssh
target, [Reach the cluster from outside its VPC](/txt/x2sdk/guides/deploy.md#reach-the-cluster-from-outside-its-vpc)
on both).

### What a new cluster allows
<a href="#what-a-new-cluster-allows"></a>
Each principal comes from the cluster's genesis:

| principal | what it is |
| --------- | ---------- |
| `root`    | the operator; passes every rule |
| `anon`    | every connection that has not logged in |
| `all`     | the role every user belongs to, `anon` included |
| `ui`      | the principal of the console's sign-in link |
| `bench`   | the benchmark tools; disabled until root enables it |
| `admin`   | the role that holds every command capability |
| `auditor` | the role that reads the audit stream |

[Principals](/txt/x2/security.md#principals) and
[Special principals](/txt/x2/acl.md#special-principals) say more about each.
These are the rules that genesis writes outside `/sys`:

```ssim
inline-command: acr 'x2db.acl:(,|/[a-rt-z])%' -report:N | ssimfilt -t -field:acl -field:perm
ACL             PERM
,all            +r
,root           +rwc
/cut,all        +rwc
/cut/nats,all   -c
/cut/nats,root  +rwc
/dev,all        +rw
/group,all      +r
/home,all       -wc
/home,root      +rwc
/nats,all       +rwc
/public,all     +rwc
/topic,all      +rwc
/tty,all        +c-rw
/txn,all        +w
/var,all        -rwc

```

A rule's key is `<path>,<principal>`, and the path of the first two rows is the
root of the tree.  `,all +r` lets every user read every stream outside `/sys`,
and `anon` is a user.  `/public`, `/topic`, `/nats` and `/cut` grant `all`
read, write and create, so a client that has not logged in can make streams
and Kafka topics there.  The console's `ui` principal writes them as
every other user does.

Under `/sys`, genesis closes the tree and grants back what a client needs to
see: the alarms, the list of capabilities, the schemas and the partition
listing:

```ssim
inline-command: acr 'x2db.acl:/sys%' -report:N | grep -v 'acl:"' | ssimfilt -t -field:acl -field:perm
ACL                      PERM
/sys,all                 -r
/sys/alarm,all           +r
/sys/audit,all           -r
/sys/audit,auditor       +r
/sys/cap,admin           +rwc
/sys/cap,all             +r
/sys/cap/cache,bench     +w
/sys/cap/conn,all        -r
/sys/cap/conn,ui         +r
/sys/cap/member,all      -r
/sys/cap/member,ui       +r
/sys/cap/metric,all      -r
/sys/cap/metric,ui       +r
/sys/cap/user,admin      +r
/sys/cap/user,all        -r
/sys/cap/userproc,admin  +r
/sys/cap/userproc,all    -r
/sys/cap/userproc,bench  +c
/sys/cmd,all             -r
/sys/cmd,ui              +r
/sys/nats,all            -r
/sys/schema,admin        +w
/sys/schema,all          +r
/sys/secret,all          -rwc
/sys/secret,root         +rwc
/sys/txn,all             +r-wc
/sys/txn,root            +rwc

```

Rules also stand on the keys of `/sys/cmd`, the stream whose keyed records are
the cluster's tables.  `/sys/cmd[],all +r` lets every user read the tables,
and rules on longer keys hide the tables that hold credentials, sessions and
users ([ACL row format](/txt/x2/acl.md#acl-row-format)).

So a new cluster suits a network where every client is trusted.  The samples
`aws-amd64-1p` and `aws-arm64-1p` serve TLS, refuse a Kafka client that has
not logged in on a TLS port, and make the user `client`.  The other samples
serve no TLS and make no user, so the address range that reaches them is
their only fence.  Take the steps below before a client you do not run
reaches the cluster.

### The network fence
<a href="#the-network-fence"></a>
`admin_cidr` and the VPC reach every port of every machine's ctrl and ext
addresses: ssh, each gateway and the console
([Reach the cluster from outside its VPC](/txt/x2sdk/guides/deploy.md#reach-the-cluster-from-outside-its-vpc)).  Give
`admin_cidr` the addresses of your own hosts and nothing wider.  Only the int
addresses reach an int address: a node admits a peer there by its address and
the cluster cookie.

- x2cli sends a token in cleartext only to its own host, so reach a node
  through an ssh tunnel: `deploy.yml` prints the line on the ssh target, and the
  same line serves the eks target
  ([Reach the cluster from outside its VPC](/txt/x2sdk/guides/deploy.md#reach-the-cluster-from-outside-its-vpc)).
- The console ([Serving and using the UI](/txt/x2sdk/guides/ui.md)) serves plain HTTP.  A token pasted into it crosses the network
  in cleartext, so open the console only from a network you trust or through
  an ssh tunnel; on the eks target, where the console runs on the pod network,
  through `kubectl port-forward`
  ([The console](/txt/x2sdk/guides/deploy-eks.md#the-console)).
- The console passes a browser that holds no token to the gateways as `anon`.
  The console port therefore opens the gateways to every address that reaches
  it ([Deploy the cluster](/txt/x2sdk/guides/deploy-ssh.md#deploy-the-cluster)).

### TLS
<a href="#tls"></a>
`tls` in the cluster file makes each gateway serve a TLS port beside each
plain port.  The certificates come from a CA of the cluster's own
([Serve TLS and name the users](/txt/x2sdk/guides/cluster.md#serve-tls-and-name-the-users),
[Serve TLS and make the users](/txt/x2sdk/guides/deploy.md#serve-tls-and-make-the-users)).

```yaml
tls: {anon: N}
```

`tls.anon: N` makes a Kafka client on a TLS port log in before its first
request.  The plain ports keep serving every protocol, and they admit `anon`.
The TLS ports of the other protocols admit `anon` too.  TLS therefore encrypts
the connections, while the network fence and the rules below decide who gets
in.  Keep `ca.key` as you keep the root token: whoever holds it signs a
certificate that every client of the cluster trusts.

### Users and tokens
<a href="#users-and-tokens"></a>
A user logs in with a token, a password, a SCRAM credential or an issuer's
JWT ([Two kinds of credential](/txt/x2/auth.md#two-kinds-of-credential)).  A
token reads `x2-<id>.<secret>`.  The cluster keeps the id and a hash of the
secret, so the secret is printed once, when the token is minted.

`users` in the cluster file names the users the deploy makes.  For each one,
`users.yml` writes the user's first token to
`temp/deploy/<cluster>.users/<user>.token`, mode 0600, on the machine that runs
the deploy:

```yaml
users:
  - {name: alice}
  - {name: bob}
```

`x2cfg -initdir:<instance> -token` prints the instance's own tokens, root's
and the console's `ui`.  Make a user on a running cluster with `user`, which
prints the user's first token:

```
user carol -create
```

Mint a narrower token with `token`.  `-perm` names the verbs the token may use,
and `-ttl` the seconds it works.  A user's own rules still decide what each
verb reaches:

```
token -create -user:alice -perm:r -ttl:86400
token -user:alice
token x2-<id> -del
```

The second line lists alice's tokens by id, and the third revokes one.  To
rotate a token, mint the new one, move the client to it, then revoke the old
one.  A token minted from a token login is that token's child, and revoking a
token revokes all of its children.  So mint a user's tokens from a login that
outlives them
([Managing tokens](/txt/x2/auth.md#managing-tokens)).  The deploy keeps the
token file of a revoked token, so delete the file before you deploy again for a
new one.

`user <u> -update -enable:N` disables a user: the gateway refuses its logins
with every credential, and the user runs no userproc.  `-maxstream`,
`-maxopen`, `-maxsession`, `-maxuserproc` and `-maxshmmb` cap what a user may
hold.  `user <u> -del` deletes a user once nothing acts under its name, and it
names each entry, userproc or session in the way
([user](/txt/protocol/x2cmd/user.md), [Users and roles](/txt/x2/acl.md#users-and-roles)).
`passwd <u>` sets a password for the clients that cannot present a token
([passwd](/txt/protocol/x2cmd/passwd.md)).

### Roles
<a href="#roles"></a>
Write each rule for a role, and give users the role.  A role is a principal
that users join, so a rule written for the role reaches every member
([Roles (RBAC)](/txt/x2/acl.md#roles-rbac-)):

```
role trading -create
user alice -addrole:trading
user carol -addrole:trading
```

`user <u> -delrole:<r>` takes a user out of a role.  Genesis makes three roles.
`all` holds every user.  `admin` holds every command capability, and root
belongs to it.  `auditor` reads the audit stream.

### A team's directory
<a href="#a-team-s-directory"></a>
Fence the team's streams under one directory.  Deny the directory to `all`,
grant it back to the team's role, and hand it to a user who administers it:

```
path /trading -create -t:dir
acl /trading -addperm:all:-rwc
acl /trading -addperm:trading:+rwc
acl /trading -update -owner:alice -sticky:Y
path /trading/orders -create
```

- The second line takes read, write and create under `/trading` from every
  user.  It lies below the root's `,all +r`, so it wins
  ([Evaluation](/txt/x2/acl.md#evaluation)).
- The third line gives them back to members of `trading`.  At one level, a
  role's grant outranks a role's deny.
- `-owner` makes alice the administrator of the directory's rules: she adds and
  removes them with no root
  ([Ownership](/txt/x2/acl.md#ownership)).  Make the owner a user.  Only root
  administers an entry that a role owns.  The owner of an entry is the
  principal that made it, so alice also administers the streams she makes
  under `/trading`, and only those.
- `-sticky:Y` lets each member add names under `/trading` while it removes
  only the entries it administers
  ([The sticky bit](/txt/x2/acl.md#the-sticky-bit)).

`/trading/orders` carries no rule of its own.  A stream gets its rights from
the walk down its path from the root, so every member of `trading` reads and
writes it, and every other user holds nothing on it.  A rule on the stream
itself, or on a key of a keyed stream, refines the walk for that stream:

```
acl /trading/orders -addperm:bob:+r
acl '/trading/kv[eu:]' -addperm:bob:+r
```

The second line lets bob read the keys of `/trading/kv` that start with `eu:`.
A Kafka client sees a topic at `/topic/<name>`.  A link there to a stream of the
team, `path /topic/orders -create -linkto:/trading/orders`, reads as the
target, so the rules of `/trading/orders` judge the topic's clients
([Making the topics](/txt/x2sdk/guides/kafka.md#making-the-topics)).  A NATS
subject `trading.orders` names the path `/trading/orders`.  A subject with no
directory above it is open to every client, so make a directory for each
family of subjects to fence
([NATS subjects](/txt/x2/acl.md#nats-subjects)).

### Closing the cluster to anon and other users
<a href="#closing-the-cluster-to-anon-and-other-users"></a>
The rules that name `all` reach `anon` too.  A rule that names `anon` outranks
them at its own level, so deny `anon` at the root and on each path where the
tables of [What a new cluster allows](#what-a-new-cluster-allows) grant
`all` a verb:

```
acl / -addperm:anon:-rwc
acl /cut -addperm:anon:-rwc
acl /dev -addperm:anon:-rwc
acl /group -addperm:anon:-rwc
acl /nats -addperm:anon:-rwc
acl /public -addperm:anon:-rwc
acl /topic -addperm:anon:-rwc
acl /tty -addperm:anon:-rwc
acl /txn -addperm:anon:-rwc
acl /sys/alarm -addperm:anon:-r
acl /sys/cap -addperm:anon:-r
acl '/sys/cmd[]' -addperm:anon:-r
acl /sys/schema -addperm:anon:-r
acl /sys/txn -addperm:anon:-r
```

A client that has not logged in then lists nothing and reads nothing, and the
console shows nothing until its reader signs in.

The `ui` principal of the console's sign-in link, whose token the playbook
prints, holds what `all` holds, so these rows leave it writing `/public`,
`/topic`, `/nats`, `/cut` and `/dev`.  Take write and create from `all` there
and grant them back to the roles that write
([Deploy the cluster](/txt/x2sdk/guides/deploy-ssh.md#deploy-the-cluster)).

To keep users apart from one another, delete the root's read grant:

```
acl / -delperm:all
```

A user then reads only where a rule grants it, such as its home directory
`/home/<user>` and the directories that still grant `all`.  The cluster leaves
the deleted row deleted.  Grant `ui` what the console should show.

### Checking a fence
<a href="#checking-a-fence"></a>
`acl -eval` adds up the rules on a path for one principal:

```
acl /trading/orders -eval -user:bob
```

`ls -l` shows each entry's owner, and a `t` at the end of a directory's flags
shows the sticky bit:

```
ls -l /trading
```

Then log in as the user and try what the fence refuses.  `$X2TOKEN` carries the
token, so no command line holds it:

```
$ X2TOKEN=$(cat temp/deploy/<cluster>.users/bob.token) x2cli -gw:127.0.0.1:<port>
> ls /trading
ls: permission denied: /trading
```

A read of a stream that bob may not read answers
`x2read.gw_error  reason:Unauthorized`.  The audit stream records each refusal
([The audit stream](#the-audit-stream)).

### Command capabilities
<a href="#command-capabilities"></a>
A command that changes the cluster, and is not a stream operation, checks a
capability: a path under `/sys/cap` whose `r`, `w` and `c` stand for the
command's verbs ([Command capabilities](/txt/x2/acl.md#command-capabilities)):

```ssim
inline-command: acr 'x2db.path:/sys/cap/%' -report:N | ssimfilt -t -field:path -field:comment
PATH               COMMENT
/sys/cap/alarm     w: raise, clear, feed or purge an alarm (alarm -update, -feed, -purge)
/sys/cap/appmsg    w: give an app layout a type number of the cluster (appmsg -create)
/sys/cap/cache     w: tune the txn caches
/sys/cap/cmt       w: force a snapshot (cmt -part -flush)
/sys/cap/conn      r: list any connection; c: create a named session; w: kill any connection or session
/sys/cap/debug     w: use the unsequenced -u command channel
/sys/cap/fault     w: create and remove faults (fault -create, -del)
/sys/cap/marker    w: set a time marker interval on a directory (path -update -markerms)
/sys/cap/member    r: watch any stream's member table
/sys/cap/metric    r: subscribe to this node's metrics at the gateway; w: publish a client's own
/sys/cap/node      w: admit, clone or take down a node (node -create, -clone, -update)
/sys/cap/part      w: configure a partition (appender, committers, retention)
/sys/cap/proc      w: kill a process for testing (proc -kill)
/sys/cap/storage   w: drain or return a commit volume (storage -state)
/sys/cap/token     w: manage other users' tokens
/sys/cap/topo      w: change a topology setting (topo -update), take a usage snapshot (usagesnap)
/sys/cap/trace     w: control tracing
/sys/cap/user      r: list any user; c: create a user or role; w: modify another user
/sys/cap/userproc  r: list others' userprocs; c: spawn userproc; w: command others' userprocs

```

The role `admin` holds every capability.  Grant a narrower one to a role of
its own:

```
role procadmin -create
acl /sys/cap/userproc -addperm:procadmin:+wc
user carol -addrole:procadmin
```

A user may always act on its own connections, userprocs and tokens.

### Clients of each protocol
<a href="#clients-of-each-protocol"></a>
Each protocol presents a credential the way its clients know how, and the
gateway logs the connection in as that credential's user.  A refused credential
ends the connection.  A client that presents none is `anon`
([Authentication](/txt/x2/protocols.md#authentication)).

| client               | credential |
| -------------------- | ---------- |
| Kafka                | SCRAM-SHA-256 or -512 from a token, SASL PLAIN, or OAUTHBEARER |
| NATS                 | CONNECT with `auth_token`, or `user` and `pass` |
| MQTT, RESP, Postgres | a user and password |
| X2 native, HTTP      | a token or a JWT as a bearer |
| WebSocket            | the credential of the protocol it carries |
| console              | a token pasted into its connect form, or an issuer's sign-in |

- Kafka SCRAM: the token's id, up to its dot, is the username, and the rest is
  the password
  ([Serve TLS and make the users](/txt/x2sdk/guides/deploy.md#serve-tls-and-make-the-users)).
- Passwords: `passwd <u>` sets one.
- JWTs: an OIDC issuer logs users in with their own identity provider.  Name
  the issuer, then bind each user to it:

```
oidc corp -create -issuer:https://login.example.com -audience:x2
user alice -update -oidc:corp
```

A JWT logs in only a user bound to its issuer, and never root or `anon`
([oidc](/txt/protocol/x2cmd/oidc.md)).  An issuer that names the console's
client, `oidc corp -update -client:<client id>`, signs the console's readers in
too ([Signing in](/txt/x2sdk/guides/ui.md#signing-in)).

### Userprocs
<a href="#userprocs"></a>
A userproc is a command that a node runs for a principal
([Userprocs](/txt/x2/userproc.md)).  It acts as the principal its `-user`
names.  Root may name any principal, and every other caller runs its userprocs
as itself.  Spawning one takes `c` on `/sys/cap/userproc`.

A principal's isolation decides what its userprocs reach on the node, and only
root sets it with `user <u> -update -confine:<isolation>`
([Userprocs](/txt/x2/security.md#userprocs)).  An `unconfined` userproc runs as
the cluster's operating system account, which reads the root token.  So make a
principal `unconfined` only where you would give it root.

### The audit stream
<a href="#the-audit-stream"></a>
`/sys/audit` holds one line per security event: a refused login, request or
command, and each token minted or revoked
([The audit stream](/txt/x2/auth.md#the-audit-stream)).  Root and the role
`auditor` read it:

```
user dana -addrole:auditor
```

```
x2read -r '/sys/audit@0..100'
```

Each line starts with its tag, such as `token_mint` or `command_refused`, and
names the user.  A line names a token by its id, never by its secret.
