## Authentication in X2
<a href="#authentication-in-x2"></a>

How a client comes to be a user, where the credential proving it is kept, and
why it is kept there.

### Table of Contents
<a href="#table-of-contents"></a>
* [Two kinds of credential](#two-kinds-of-credential)
* [What a token is](#what-a-token-is)
* [Why the cluster stores no secret](#why-the-cluster-stores-no-secret)
* [Where the plaintext lives](#where-the-plaintext-lives)
* [Naming the cluster](#naming-the-cluster)
* [Seeding an instance](#seeding-an-instance)
* [How a client finds its token](#how-a-client-finds-its-token)
* [The mechanisms a gateway offers](#the-mechanisms-a-gateway-offers)
* [Managing tokens](#managing-tokens)
* [Signing an AI client in with OAuth](#signing-an-ai-client-in-with-oauth)
* [Setting a password](#setting-a-password)
* [SCRAM credentials](#scram-credentials)
* [The audit stream](#the-audit-stream)
* [Limits](#limits)

### Two kinds of credential
<a href="#two-kinds-of-credential"></a>

A user proves who they are one of two ways, and the two are told apart by who
does the presenting.

A **password** is typed by a person.  It is low-entropy, because a person has
to remember it, and it is long-lived, because changing it is a chore.

A **token** is presented by a program.  It is generated rather than chosen, so
it can be as wide as the platform likes; it is minted per client and revoked
individually; and no person ever sees it, so nothing is lost by making it
unreadable.

Every client of the native protocol is a program, so the native protocol
carries a token or nothing at all, and a gateway refuses a password offered
over it.  No tool in this repository takes a password on its command line, and
x2ui offers no place to type one.  This is not a matter of taste: a command
line is visible to every process on the machine through `ps`, it lands in
shell history, and it is echoed into CI logs.  A credential that travels there
is a credential that has been published.

Passwords remain, because third-party clients need them.  A Kafka consumer
authenticates with SASL PLAIN or SCRAM and has no way to present a bearer
token.  MQTT, RESP and Postgres clients are in the same position.  So the
Kafka, MQTT, NATS, RESP and Postgres front ends accept a password, and the
native protocol and HTTP accept a bearer alone: a token, or an OIDC issuer's
JWT (`oidc`).  NATS accepts either, because its CONNECT carries a field for
each.

### What a token is
<a href="#what-a-token-is"></a>

A token reads as two parts joined by a dot:

```bash
x2-MnFx5Po2+ESq./b/IfqpXRVzn6I+ToPhQpvDT4Xv2dcQ9
\_____________/ \_________________________________/
       id                     secret
```

The **id** is public.  It names the token, it is what a listing shows, and it
is safe to write in a log or quote in a bug report.

The id opens with `x2-`, so a token says what it is wherever it turns up — in a
config file, in a paste, in a scanner's report on a repository.  Base64 spells
its output with letters, digits, `+` and `/`, so a `-` anywhere in a credential
can only be that marker.

The **secret** is 24 random bytes, which is 192 bits.  It is what proves the
holder is the holder.

The two halves are both base64 and neither carries padding, so the dot between
them is the only separator in the whole credential.  The id is a prefix of the
credential, which means anything that needs to know *which* token it is
looking at gets the same answer from the id alone or from the credential
whole — a property revocation relies on, since an operator has the id and a
holder has the credential.

One record type describes a token, and the two parties to it fill in
complementary halves.  The cluster's row carries the id and the hash and no
secret, because verifying is all it does.  A holder's row carries the whole
credential and no hash, because presenting is all it does.  Reading a row
therefore tells you whose copy it is, and neither copy can be turned into the
other: the hash does not yield the secret, and the secret is not what the
cluster compares against.

### Why the cluster stores no secret
<a href="#why-the-cluster-stores-no-secret"></a>

Consider what minting a token has to do.  The gateway that mints it is not the
only one that will verify it: a client may connect to any gateway on any
node, and every one of them has to recognize the token.  So the new token has
to travel, and in X2 a fact travels as a record on `/sys/cmd`.

Now look at what `/sys/cmd` is.  It is durable, and every node keeps it on its
disk.  Its access rules keep the credential tables from a client.  A client
reads the cluster's tables through the stream's keys, and the keys of
`x2db.token`, `x2db.userpass` and `x2db.scramcred` are denied to every
principal.  But the access rules govern the read path through the gateway, and
the copies of the stream on every node's disk are outside it.

A token row containing the secret would therefore hand every token in the
cluster to anyone who could read the command stream, from disk, on any node,
forever.  The problem is not the access rule; it is that the secret was
written down at all.

So the row records the id and a SHA-256 of the secret.  Verification hashes
what the client presented and compares.  What the cluster keeps is not a
credential and cannot be replayed as one, which makes the row safe to commit,
safe to replicate, and safe to leave on disk.

Passwords are stored the same way and always have been: `x2db.userpass` keeps
a `crypt` hash, never a password.  The hash function differs because the input
does.  A password is low-entropy, so it needs a deliberately slow hash to make
guessing expensive.  A minted secret is 192 bits wide, which no amount of
guessing reaches, so a fast hash is enough — and a fast hash is what belongs on
the connection path, where every authentication pays for it.

### Where the plaintext lives
<a href="#where-the-plaintext-lives"></a>

The secret exists in exactly two places, and neither is a stream.

The first is the answer to the mint that produced it.  A `token -create`
returns the whole credential to the client that asked, once, on that client's
own connection.  Nothing repeats it.

The second is whatever the holder saved it to.  For the cluster this working
directory is an instance of, that is the instance directory.  For any other, it
is the user's own store.

The consequence is worth stating plainly: **a lost token cannot be recovered,
only replaced.**  There is no command that reads a secret back, because there
is nowhere to read it from.  If a client loses its credential, mint another
and revoke the old one — which is the hygiene that situation calls for anyway.

A protected stream would be the other design: keep the plaintext on a
`/sys`-level stream that only `root` may read.  It is rejected because a stream
is exactly the wrong container for a secret.  A stream is stored on every
node's disk and replicated between nodes; an access rule governs the read path
through the gateway and governs neither.  Hashing removes the secret from both
at once, and it means one mistaken access rule leaks nothing usable
rather than leaking every credential in the cluster.

### Naming the cluster
<a href="#naming-the-cluster"></a>

A token is minted by one cluster and means nothing at another.  A developer
with several clusters running therefore holds several tokens for the same
principal, and something has to say which is which.

That something is the cluster's key: the environment name the topology is tied
to, or the topology's own name when it names no environment, with a nickname
set through topology options winning over both.  It is a name a person reads —
`dev1`, `cloud1-1` — and it is published in two places that must agree.  A
locally created instance records it in its instance directory as the `x2env`
variable, beside the ports.  A gateway reports the same name to every client
that connects, before authentication, as part of the message that opens the
session.

That second point is what makes the naming work for a cluster reached over the
network, where there is no instance directory to consult.  The client learns
the cluster's name from the cluster itself, at the one moment it has to choose
which credential to present.

### Seeding an instance
<a href="#seeding-an-instance"></a>

A cluster with no credential in it cannot be reached.  A credential compiled
into the shipped binary is worse: every deployment then shares one, and no
operator can change it.  Neither is acceptable, so the first credentials are
created per instance, at the one moment that lays down an instance's initial
state — filesystem creation.

`x2fs -create` mints one token for every principal the configuration defines,
and writes the two halves to the two places that need them:

- the cluster's **genesis**, its initial state, receives the row: id and hash.
  Every gateway therefore knows the token from the start.
- **`<initdir>/data/atfdb/token.ssim`**, mode `0600`, receives the credentials
  themselves, one row per principal.

Both are written locally, in one pass, with nothing running to be asked.  This
is what makes a local cluster usable with no configuration and no typing: the
gateway can verify a token that no client has yet presented, and the client can
present one without ever talking to the cluster to get it.

`anon` is skipped.  It is the identity a connection holds before it
authenticates, so a credential proving `anon` would prove nothing.

The principals a release defines are the platform's own: the users `root`,
`anon`, `bench` and `ui`, and the roles `all`, `admin` and `auditor`.  A
temporary instance, the one `x2sup -temp` creates, also reads the data root
`test/data`, which adds `alice`, `bob` and `charlie`.  It gives them their
homes and the grants the comptests exercise, so `x2cli -user:alice` works
against a local instance.  On a deployed cluster that name belongs to nobody.
`x2fs -layer` names such a root, and a layer only adds rows: a key that the
x2 data already holds stops the create.

The file's permissions are the whole of its protection, and they have to be,
because it holds every principal's credential.  The reasoning is that anyone
who can read the instance directory is already the operator of that instance.
Knowing a gateway's port number buys nothing without it, since the token is
random.  Note the limit of that claim: it is a statement about the token path.
A front end that accepts passwords is reached the same way it always was, which
is why nothing ships with a password.

The instance directory is the only destination of `x2fs -create` itself.  The
user's own store is never written here, because several local instances would
collide in it.

### How a client finds its token
<a href="#how-a-client-finds-its-token"></a>

Every client tool takes `-user`, naming the principal to become.  `-r` is
shorthand for `-user:root`.  The tool then finds the credential itself:

1. **`-token`**, when the caller passed one outright.
2. **The instance directory**, consulted by running `x2cfg -token`, which
   prints one `x2token_<user>=<credential>` line per token the local instance
   holds.
3. **`~/.x2/token.ssim`**, matched on the principal and the cluster's name —
   the store for every cluster this working directory is not the instance of.
4. **credd**, which holds the token unlocked in memory under the name
   `x2.<cluster>.<principal>`.  A service that starts clients keeps its token
   there, so no command line, environment or file of a child carries it.
5. **`$X2TOKEN`**, but only when no principal was named.  This is how a
   non-interactive run passes a credential without putting it in a command
   line.

The ordering has one deliberate asymmetry.  Naming a principal and naming a
secret are different requests, so they do not fall back to one another: a run
that says `-user:alice` will never use `$X2TOKEN`, because a shell that happens
to hold root's token would otherwise silently authenticate as root.  A named
principal rules that out.

A client that names no principal and holds no token sends no credentials and
becomes `anon`.  This is the ordinary case for a reader of public streams, and
it costs no authentication round trip.

Every connection with no credential shares the one `anon` row, so the caps on
that row bound all of them together.  The genesis seeds `anon` with
`maxstream:10000`: once anon owns that many streams, a create as anon is refused
with `stream cap reached` until root deletes some or raises the cap with
`user anon -update -maxstream:<n>`.  A cluster made before the seed carries
`maxstream:0`, which means no cap, until root runs that command.

Ports and credentials are fetched separately on purpose.  `x2cfg -p` prints
ports and `x2cfg -token` prints credentials, and the documented
`eval $(x2cfg -p)` idiom therefore puts no secret into a shell environment.
Nothing that authenticates reads a token from the environment anyway — a client
runs `x2cfg` for the one token it needs.

### The mechanisms a gateway offers
<a href="#the-mechanisms-a-gateway-offers"></a>

Two lookups exist, one per credential kind, and which front end a client
arrives through decides which it may reach:

| Front end                                                 | Credential                                                        | Looked up in |
| --------------------------------------------------------- | ----------------------------------------------------------------- | ------------ |
| X2 native protocol (`UGAuthMsg`, mechanism `OAUTHBEARER`) | bearer token or OIDC JWT                                          | `x2db.token`, `x2db.oidc` |
| HTTP (`Authorization: Bearer`)                            | bearer token or OIDC JWT                                          | `x2db.token`, `x2db.oidc` |
| HTTP sign-in page (`/oauth/authorize`)                    | username and password, or a token                                 | `x2db.userpass`, `x2db.token` |
| NATS (`auth_token` in `CONNECT`)                          | bearer token or OIDC JWT                                          | `x2db.token`, `x2db.oidc` |
| Kafka (SASL `OAUTHBEARER`)                                | bearer token or OIDC JWT                                          | `x2db.token`, `x2db.oidc` |
| Kafka (SASL `PLAIN`), MQTT, NATS, RESP, Postgres          | username and password                                             | `x2db.userpass` |
| Kafka (SASL `SCRAM-SHA-256`, `SCRAM-SHA-512`)             | username or token id, and a proof of the password or token secret | `x2db.scramcred` |

The native protocol's mechanism registry is `x2db.sasl_mech`, and it holds
`OAUTHBEARER` alone, so a `UGAuthMsg` naming any other mechanism answers
`bad_mechanism`.  A client with no credential sends an empty `UGAuthMsg` and
keeps the identity the connection was accepted with, which is `anon` over a
plain socket.

The two lookups never reach each other.  A password is never accepted as a
token, and a client declares which it is offering before offering it.  Kafka
SCRAM takes either: a token's SCRAM row is keyed by the token id, which begins
`x2-` as no principal name does, so the username says which it is.  A refusal does not say which half was wrong:
an id that names no token and a secret that does not match both answer
`bad_credentials`, because an id is public and distinguishing the two would
confirm ids to whoever guessed one.

### Managing tokens
<a href="#managing-tokens"></a>

The `token` command mints, lists and revokes.  A user manages their own
tokens: a revoke takes the user's whole login, so a login on a token that
withholds a verb revokes none, and a mint from a token login needs that token
to stand, unexpired and unrevoked, on the gateway that runs the mint.  Managing
another principal's needs write permission on `/sys/cap/token`, the capability
entry that gates it.

A listing shows ids, never secrets — the secrets are not there to show.  It
shows each token's perm and the moment it expires: the earliest expiry along its
parent chain.

A token stops working when it is revoked, or when it expires.  `-ttl:<seconds>`
mints a token that works that long.  A token minted from a password or
certificate login without `-ttl` works until it is revoked.  A token minted from a
token login is that token's child: it holds no verb its parent withholds, it
expires no later than its parent, and it stops working when its parent stops,
whichever gateway judges it.  The first token that `user -create` mints for the new
user follows the same rule: a create from a token login makes that token its parent.
A session open on a token ends when any token up its parent chain expires.
A revoke therefore ends every token minted under the revoked one, and every token
minted under those.

WARNING: root's deploy token (`x2cli -r`) is the parent of every token minted with
it, for any user, the first token of each user it creates included.  To replace a lost token, mint the new one from a password login,
or from a token other than the one you revoke; revoking the token you minted from
also revokes what you minted.

A login lasts as long as its token: the gateway ends a
connection's login when the token that proved it is revoked, and again when the
token expires.  The client's reconnect then presents a dead token and is
refused.  An HTTP request logs in on every request, so it stops on its next one.

`-perm` mints a token that may use fewer verbs than its user holds:

```
echo 'token -create -perm:r -ttl:86400' | bin/x2cli -r
```

The letters are the verbs of an ACL: `r` reads, `w` writes and `c` creates and
removes entries.  The gateway holds a token to its letters on a stream: a
read, a write and the open that each needs.  On a command it checks `w` alone:
a token without `w` may run no command that changes the cluster, and a token
with `w` runs every command its user may run.  So `-perm:r` is the read-only
credential.  It reads what its user may read, and the gateway refuses it every
write to a stream and every command that changes the cluster, root's token
included.  Hand such a token to a program that only
needs to look, an AI client on `/mcp` above all.  The text such a client reads
can carry instructions nobody meant it to follow, and the token is what keeps
it from acting on them.  A token minted without `-perm` may use every verb its
user holds.  `-perm` is set at the mint and never changes, and minting is a
change, so a read-only token cannot mint a wider one.

### Signing an AI client in with OAuth
<a href="#signing-an-ai-client-in-with-oauth"></a>

A local AI client such as Claude Code, Cursor or VS Code takes a header, so the
user pastes a read-only token into its config.  A cloud client such as claude.ai
or ChatGPT takes no header.  It connects through the authorization of the MCP
specification, which is OAuth 2.1, and the gateway serves that authorization
itself.

Add the server to the client by its URL alone, `https://<host>/mcp`.  The
client opens a page of the gateway in the browser.  Sign in there as an x2 user,
with the user's password or with a token of the user, and allow the access.
The client then holds a token of its own:

- the token is an `x2db.token` row of the user, minted with `-perm:r`, so it
  reads what the user may read and changes nothing;
- it works for 30 days, and the client signs in again after that, since the
  gateway issues no refresh token;
- `token` lists it beside the user's other tokens, and `token -del` revokes it,
  which ends the client's logins as for any token.

A token signs a user in only when it may use every verb of its user.  A
`-perm:r` token signs nobody in, so a read-only client cannot mint itself a
token with a longer life.  A failed sign-in closes the connection, and the
password is judged under the same per-pass bound as every other password login
of the gateway.

The client registers with the gateway first, and the gateway keeps no table of
clients: the `client_id` it answers with carries the client's name and its
redirect URIs.  The page names the host that the client receives the access at,
and it warns when that host is the user's own machine, since any program there
could have asked.

A cloud client reaches the gateway from the internet, so it needs a public
HTTPS address in front of `/mcp`, `/oauth/` and `/.well-known/oauth-`.  The
nginx of x2ui forwards all three and states the scheme in `X-Forwarded-Proto`.
The front door of an env passes them past its company sign-in, because the
client calls them from its own servers with no session; an `x2rdb.cnamebypass`
row of the env's cname names each path.
The documents and the redirects name URLs on the host and scheme the request
arrived with, so a proxy in front must pass the `Host` the client used.

A request on `/mcp` that carries no credential is answered 401, with the
address of the protected-resource metadata in `WWW-Authenticate`.  A pasted
token keeps working for a client without OAuth.

### Setting a password
<a href="#setting-a-password"></a>

`passwd [<user>]` asks for the new password at the terminal and hashes it
before anything is sent.  With no user named it changes the caller's own, which
needs no permission; naming another user needs write permission on
`/sys/cap/user`.

The hashing happens on the client, and the reason is the command log.  A
mutating command's entire text is committed to `/sys/cmd` — durable, and stored
on every node's disk — so a password written
into a command line would be published in the clear to exactly the log that
made storing token secrets unacceptable.  What travels instead is
`user <u> -update -passhash:<hash>`, and the password never leaves the machine
it was typed on.  For the same reason there is no option that takes a password
directly: an option like that would put it in argv, where `ps`, the shell
history and every CI log would have it.

`passwd` is answered by the client rather than by the cluster, and its
`x2db.cmd` row says so: the row names `x2cli` as its answerer.

What this protects and what it does not: the hash on the log cannot be replayed
as a password, but a hash of a memorable password can be attacked offline by
anyone who reads the log.  Token secrets escape this because 192 random bits
have no dictionary; a chosen password does not.  Passwords are here so that a
third-party client which can only speak `PLAIN` has a way in, and a generated
password is the only kind this storage is strong enough for.

### SCRAM credentials
<a href="#scram-credentials"></a>

A Kafka client configured for SASL SCRAM proves its password without sending
it (RFC 5802).  The client stretches the password with a salt and an
iteration count into a salted password, derives a client key and a server key
from it, and the exchange with the gateway is two rounds: the client sends its
nonce and username, the gateway answers the salt, the iteration count and the
two nonces joined, the client sends a proof computed over the whole exchange,
and the gateway answers a signature the client checks in turn.

The gateway keeps what lets it verify a proof and sign an answer, and nothing
that is the password: per user and mechanism a row of `x2db.scramcred` holds
the salt, the iteration count, the stored key (the hash of the client key) and
the server key.  A `crypt` hash cannot serve this, so the SCRAM rows are their
own, and they travel `/sys/cmd` the way a token's hash does, since neither key
replays as the password.  What a reader of the log can do with them is what it
can do with the `crypt` hash: an offline guess at a memorable password, which
is why a key read of either row is refused to everyone (`x2db.acl` on
`/sys/cmd[x2db.scramcred:]` and `/sys/cmd[x2db.userpass:]`).

`passwd` sets the SCRAM rows beside the `crypt` hash.  At the terminal it
computes, for each mechanism, a fresh salt, 4096 iterations and the two keys,
and the command it sends is `user <u> -update -passhash:<hash>
-scram:<mech>,4096,<salt>,<stored_key>,<server_key> -scram:...`, the salt and
keys base64; so one password serves PLAIN and SCRAM alike, and the password
never leaves the machine it was typed on.  `-scram:<mech>,-` removes one
mechanism's credential.  The rule for who may run it is the password's: a
user's own, or an administrator's for anyone.

A token that `token -create` or `user -create` mints holds SCRAM rows too, so a
Kafka client logs in with no password at all: the token id is the username and the token secret, the part after the
dot, is the password.  The mint is the only moment the secret exists, so the
gateway derives the rows then, one per mechanism, keyed `<token id>/<mech>`,
and the token row's own hash stays as it was.  A token minted before the rows
existed has none, nor has a token an OAuth client trades a code for; neither
logs in over SCRAM.  A
SCRAM login on a token takes the token's `perm` and expiry, as a bearer login
does; an expired token, or one whose parent is revoked, answers as a wrong
proof does, and `token -del` deletes its rows.  Kafka's own credential APIs
(AlterUserScramCredentials, DescribeUserScramCredentials) stay unadvertised:
credentials are configured through x2.

### The audit stream
<a href="#the-audit-stream"></a>

`/sys/audit` holds one line per security event, which root and the role
`auditor` read.  A line begins with its tag:

| tag                      | writer                    | event |
| ------------------------ | ------------------------- | ----- |
| `access_violation`       | gateway                   | a request refused outside a command |
| `authentication_failure` | gateway                   | a login refused |
| `tls_handhake_failure`   | gateway                   | a TLS handshake failed |
| `token_revoke`           | gateway                   | a token revoked |
| `command_refused`        | each process that refuses | a command refused for permission |
| `token_mint`             | gateway or office         | a token minted |

- `access_violation` names the principal and the stream of a read, subscribe,
  produce or protocol request (Kafka, NATS) that the gateway refuses itself.
  A session writes at most 8 in 10 seconds, and its next line counts the
  lines held back (`dropped`).
- `command_refused` names the principal refused (`user`), the caller when the
  principal is another (the run user of a userproc), the path or capability
  refused (`stream`), the command, the session and the request id, and never
  the command's arguments, which may carry a credential.  Each process that
  refuses a command writes one, so the lines of one refusal name the same
  request.  A caller gets at most 8 in 10 seconds from each process; the next
  line counts the lines held back (`dropped`), and so does the trace counter
  `n_cmd_refused_dropped`.
- `token_mint` names the token's id, user, verbs, expiry and parent, and the
  caller whose login minted it, and never its hash or secret: `token -create`,
  an OAuth token grant and `user -create`'s first token each write one.

### Limits
<a href="#limits"></a>

**A runtime-created user's first credential is printed once.**  `user -create`
writes the principal, the user row, the home directory and its access rules, and
mints the user's first token, which only its output carries; a user whose first
token is lost gets another from `root`, or from a principal holding w on
`/sys/cap/token` when the user runs confined or under exactly that principal's
isolation; root alone mints for any other user.
