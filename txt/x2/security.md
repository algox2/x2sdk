## X2 security
<a href="#x2-security"></a>

This page is the map of X2's security.  It says who can act on a cluster, how a
connection proves who it is, what each principal may do, and where a credential
or a secret is kept.  Each part has a page of its own, and the map links to it.
[Securing a cluster](/txt/x2sdk/guides/security.md) takes an operator through
the steps that fence a cluster.

### Principals
<a href="#principals"></a>

A principal is a user or a role.  The cluster holds its principals in
`x2db.principal` and its users in `x2db.user`.  A user joins a role through
`x2db.userrole`, and every user belongs to the role `all`.

Two users are special.  `root` passes every access check at the gateway.  `anon`
is the user of a connection that has not authenticated, and it holds no
credential.  A seeded instance also carries `ui`, the principal that x2ui reads
the cluster as, and `bench`, the principal of the benchmark tools.  `bench` is
unconfined, and it is disabled when the cluster is created: it logs in once x2's
`root` runs `user bench -update -enable:Y`.
[acl.md](/txt/x2/acl.md#special-principals) says what each one may do.

### Authentication
<a href="#authentication"></a>

Every connection authenticates as one principal, or stays `anon`.  A gateway
accepts four kinds of credential:

| credential  | the cluster stores                          | page |
| ----------- | ------------------------------------------- | ---- |
| token       | the id and a SHA-256 of the secret          | [auth.md](/txt/x2/auth.md#what-a-token-is) |
| password    | a `crypt` hash                              | [auth.md](/txt/x2/auth.md#setting-a-password) |
| SCRAM       | salt, iterations and the two keys           | [auth.md](/txt/x2/auth.md#scram-credentials) |
| certificate | nothing; the CommonName names the principal | [protocols.md](/txt/x2/protocols.md#authentication) |

Which protocol accepts which credential is a table in
[protocols.md](/txt/x2/protocols.md#authentication).  A refused credential ends
the connection.

The cluster keeps no credential secret.  A row above carries what verifies a
credential and never the credential itself.  The access rules deny every
principal a read of the credential tables' keys.

The nodes share one value that a userproc never reads, the fabric cookie in
`<initdir>/fabric.cookie`, mode 0600.  Every fabric datagram carries it, and a
txn drops a datagram without it before any handler reads it, so a sender that
never read the instance directory sends nothing a txn acts on.  A confined
userproc cannot open the instance directory, and a byoj userproc runs only in
a container that keeps the instance directory, the host network and the node's
processes out of reach (bringing your own jail, in
[confinement](/txt/x2/confinement.md#bringing-your-own-jail)).  The cookie
travels in clear, so a host that reads fabric traffic learns it: the fabric is
a closed network that only cluster nodes join.

### Where the plaintext lives
<a href="#where-the-plaintext-lives"></a>

A token is plaintext in four places, all outside the cluster:

| place                             | holds                          | protected by |
| --------------------------------- | ------------------------------ | ------------ |
| `<initdir>/data/atfdb/token.ssim` | every principal's token        | mode 0600 |
| `~/.x2/token.ssim`                | the user's tokens, per cluster | mode 0600 |
| `-token:` on a command line       | one token                      | nothing; `ps` shows it |
| `$X2TOKEN`                        | one token                      | the environment |

A token works until `token <token> -del` revokes it or the TTL it was minted
with runs out, and `token -create -perm:r` mints one that only reads.
[auth.md](/txt/x2/auth.md#where-the-plaintext-lives) describes each place.

### Authorization
<a href="#authorization"></a>

Access hangs off the path.  A row of `x2db.acl` grants or denies read, write or
create on a path to a principal.  A gateway walks the path from the root to the
stream, so a grant on a directory reaches what is under it.  A row may also name
some keys of a stream, and the rule then covers those keys alone.

A command that is no stream operation checks a capability, a path under
`/sys/cap` such as `/sys/cap/userproc` or `/sys/cap/token`.  The role `admin`
holds every capability.  A user row also caps what its principal may hold:
streams, open streams, sessions, userprocs and shared memory.  A cluster below
the `service` runlevel refuses userprocs, and at `singleuser` it admits root
alone.

[acl.md](/txt/x2/acl.md) gives the rules, and
[acl.md](/txt/x2/acl.md#command-capabilities) lists the capabilities.

### Transport
<a href="#transport"></a>

A gateway serves each protocol on a plain port.  Started with `-tlsconf`, it
also serves the TLS port of each protocol.  A row of `x2db.tlsconf` names the
key, the certificate and the CA.  With `mtls:Y` the gateway refuses a client
that shows no certificate.  TLS 1.2 is the floor.  The gateway also listens on
a unix socket in the instance directory.

### The cluster's operating system account
<a href="#the-cluster-s-operating-system-account"></a>

Every process of a node runs as one operating system account.  A node that
runs in a container runs as root inside it.  The account owns the instance
directory, with `token.ssim` in it, and the cluster's stored data.

WARNING: a process of that account holds every principal's rights.  It reads
`token.ssim`, and it reads the cluster's data past every access rule.  The
boundary of a cluster is the boundary of its account.

### Userprocs
<a href="#userprocs"></a>

A userproc is a command that a node runs for a principal
([userproc.md](/txt/x2/userproc.md)).  The node runs it under an
isolation, which decides what it can reach
([confinement.md](/txt/x2/confinement.md)):

| isolation    | the command reaches |
| ------------ | ------------------- |
| `confined`   | its own directory, read-only system files, the network |
| `byoj`       | what the principal's own container holds |
| `unconfined` | everything the cluster's account reaches |

The topology fixes a ceiling at genesis, the loosest isolation that a command
of the cluster may run under, and no command loosens it afterwards.  x2's
`root` user sets each principal's isolation, and no capability sets it.  The
platform's residents, its own programs, pass over the ceiling.  A new
principal is `confined`, and so is a topology that names no ceiling.

WARNING: an unconfined userproc runs as the cluster's account, so it can read
the token of x2's `root` and act as x2's `root`.  Where that account holds
passwordless sudo, it can act as the host's root too.  Make a principal
`unconfined` only where you would give it x2's `root`.  By default, x2's `root`
and `bench` users are `unconfined`.  Only x2's `root` mints a token for, or
sets the password of, a user whose isolation is looser than the caller's.
