## credd: Rules
<a href="#credd-rules"></a>

credd holds a person's tokens and ssh keys, sealed under one master password in
`~/.ssh/credd`, and serves them unlocked from a daemon for the length of a login.
Its rules are `dev.llrule` rows (`llrule credd`) and the comments of `cpp/credd/`.
[creddb](/txt/ssimdb/creddb/README.md) is its store,
[lib_cred](/txt/lib/lib_cred/README.md) its client, and the
[credd README](/txt/exe/credd/README.md) its usage.  What follows is the design
that the source does not state.

### Decisions
<a href="#decisions"></a>

**The sealing protects the disk.**  The daemon's socket admits its own user, and
the daemon checks the peer's uid on every connection.  So a backup, an image or a
copied home directory holds ciphertext alone.  A process that runs as the same user
while the daemon is up gets the answers the person gets, which is the guarantee
ssh-agent gives.  `CREDD_PASSWORD` answers the password prompt for a test or a shell
rc, and the same trust boundary covers it: the same user reads the environment.

**One daemon, persistence optional.**  A store with a master record is a
workstation's, unlocked by a password.  A service host runs the same daemon with
`-nostore`: it reads and writes no table, draws the key that seals its secrets
from the system random source, and takes each credential through `-seed` over its
socket.  A secret then lives exactly as long as the process.  A seeded credential
is sealed as a stored one is, so the agent reload feeds both through one path.  The
storeless daemon refuses a reload, since it has no file to read, and derives no
public half, since that puts the private key in a file.  A CI runner runs it: a
script seeds the key that a protected CI variable carries and names the agent in
`SSH_AUTH_SOCK`.

**Rotation has one owner per store.**  On a workstation the store is the source of
truth, so credd calls the provider's API to rotate a token that may rotate itself.
GitLab's refusal, 401 or 403, falls back to printed steps, because a person can
still reissue the token.  Any other failure leaves the store as it was, since
GitLab may or may not have rotated.  On a service host whatever seeds the token
owns its rotation, because a rotation revokes the old value that every other copy
still holds.

**The provider vocabulary is compiled in.**  credd runs from a login shell in any
directory, where no tree is at hand, so `creddb.kind`, `creddb.perm` and
`creddb.role` are gstatic tables.  The row is the whole of a new provider: its
prefix, its multiline flag, its mint and rotate endpoints and its renewal steps
(`creddb.kind howto`).  `dev.cred` stays in the tree and is read through `-in`,
because compiling it in would put this tree's credential names into a package that
excludes them.

**One table, one verb.**  A token, an ssh key and a link are rows of
`creddb.cred`, told apart by kind, and `-add` adds any of them.  A first design
held tokens and keys in two tables: every loop ran twice, and a person guessed
which of `-add` and `-import` did what.  A link names another credential and holds
no secret, so a name a tool expects, such as `gli-mr`, stands for whichever token
the person chooses.

**gli keeps its token until asked.**  Every checkout's gli on a machine reads one
`gli.ssim`.  A gli built before credd keeps a `lib_gli.Servercred` line as text and
uses the token left in the record; a gli built with credd prefers credd and falls
back to that token.  Dropping the token is a separate answer, given once every gli
on the machine knows credd.

**A tool declares the credential it needs.**  GitLab offers a token a dozen scopes
and five roles.  The person who writes a tool knows what it does, and the person who
mints a token for it does not, so `dev.cred`, `dev.credrole` and `dev.credperm`
record the answer once.  Mapping gli's verbs to scopes was weighed and dropped:
classic scopes reduce to `read_api` and `api`, the role is the part that varies,
and a list of the verbs a tool runs would be written by hand anyway.  A group token
and a project token are kinds of their own, because GitLab gives each its own
scopes, page and steps.  credd mints with the person's own token, and GitLab
decides who may; a refusal ends in a printed request for someone who may.

### Deferred
<a href="#deferred"></a>

One agent answers per machine, and it is credd's.  An ssh wrapper asks the daemon where that
agent is, through `lib_cred::Probe`, so `ssh -A` forwards a key added since the last
login.  An agent already in the environment still wins, because it is usually one
forwarded in by whoever opened the session.  Beneath both, a machine with no credd
gets a private agent under `~/.ssh/` loaded from `~/.ssh/id_rsa`, the last
arrangement that reads a key off disk.  It goes when every machine runs credd.

The storeless daemon keeps the standing secret a runner starts from.
`GITLAB_SSH_PRIVATE_KEY` is a protected CI variable, so the key exists before the
job, is the same for every job on every runner, and goes to whatever asks.  In the
ideal final state a runner holds no such variable: the CI system asserts who the job
is, and credd mints or fetches a credential against that identity, which expires
with the job.  Seeding over the socket lands the minted credential nowhere durable;
the identity assertion is the part still missing.

### Reasons
<a href="#reasons"></a>

- `credd.oldbuild`: a daemon of another build fails to reload a row of a kind it does not know, and the change goes unserved.
- `credd.writer`: a dead daemon loses nothing, since a verb writes the files itself.
- `credd.seal`: the store's mode 0700 guards the plaintext attributes.
- `credd.password`: asking once the name is judged free means a mistyped password loses no answer.
- `credd.lock`: no credd signals another.
- `credd.tokenfile`: a tool parses credd's answer and the file one way.
- `credd.plaintext`: the agent gets a key on a pipe.
