## passwd - Set a password, prompting for it locally and sending only its hash


### Syntax
<a href="#syntax"></a>
```usage
passwd: Set a password, prompting for it locally and sending only its hash
Usage: passwd [[-user:]<string>]
    OPTION  TYPE    DFLT  COMMENT
    -n                    Show numeric output (default: human-readable)
    -ssim                 Print raw ssim tuples instead of a table
    -help                 Display help and exit; alias -h
    -u                    Use unreliable channel (debugging)
    -count                Show line count
    -v                    Verbose output
    [user]  string  ""    Principal whose password to set (default: the caller)
```

### Description
<a href="#description"></a>

`passwd` sets a principal's password.  It runs on the client, prompts twice at the
terminal, and sends the cluster a `user -update -passhash:<hash>` carrying the hash
-- the password itself never leaves the machine it was typed on, and never appears
in a command line the audit stream records.

Naming no principal changes the caller's own password.  Naming another one is
allowed to a principal holding write on `/sys/cap/user`, and refused by the cluster
otherwise; the client refuses only the case it can be sure of, which is a session
that has not authenticated at all.

The prompt is why there is no REST endpoint.  A caller that already holds the hash
reaches `POST /api/v1/user?update=Y&passhash=<hash>` directly.

### Sample output
<a href="#sample-output"></a>
No sample is recorded for `passwd`.

### REST endpoint
<a href="#rest-endpoint"></a>
`passwd` is answered by every process matching `x2cli-0-0`.

It is reached from x2cli and answers no REST endpoint.
