## token - List, mint and revoke the bearer credentials programs sign in with


### Syntax
<a href="#syntax"></a>
```usage
token: List, mint and revoke the bearer credentials programs sign in with
Usage: token [[-name:]<string>] -user:<string> -perm:<string> [options]
    OPTION   TYPE    DFLT  COMMENT
    -n                     Show numeric output (default: human-readable)
    -ssim                  Print raw ssim tuples instead of a table
    -help                  Display help and exit; alias -h
    -u                     Use unreliable channel (debugging)
    -count                 Show line count
    -v                     Verbose output
    [name]   string  ""    Token id (x2-<id>); empty = all.  The gateway refuses a whole token
    -create                (action) Mint a new token for -user
    -del                   (action) Revoke the named token
    -user    string        Principal the token is for (with -create), or to list
    -perm    string        (with -create) Stream verbs the token may use, of rwc; commands check w
    -ttl     int     0     (with -create) Seconds the token works; 0 = it never expires
```

### Description
<a href="#description"></a>

A token is a bearer credential a principal presents instead of a password, and it
is what a program uses to authenticate.  `token` lists, mints and revokes them.

A token reads `x2-<id>.<secret>`.  The `x2-` in front is what makes a token
recognizable wherever it turns up, in a config file or a paste or a scanner's
report on a repository.  The id names the token and is the half a listing shows;
the secret is the half that proves the holder is the holder.
[Authentication in X2](/txt/x2/auth.md) says where each half goes and why the
cluster keeps only one of them.

The positional argument names one token by its id, and the listing then shows
that token alone.  The gateway refuses a command that carries a whole token,
because the command log keeps every command line.  `-create -user <principal>` mints one
and prints it; that is the only time its value is shown, because what the
cluster stores is not the token itself.  `token <id> -del` revokes one.  Minting
or revoking a token for another principal requires write on `/sys/cap/token`.  A
principal manages its own: a revoke takes its whole login, so a login on a token
that withholds a verb revokes none, and a mint from a token login needs that
token to stand, unexpired and unrevoked, on the gateway that runs the mint.

A token minted by a login that signed in with a token is that token's child: it
holds no verb its parent withholds and expires no later than its parent.  The
gateway that runs the mint records the parent, whichever gateway it is.

WARNING: revoking a token revokes every token minted from it, the tokens minted
for other principals included.  `token -create -user:alice` run with root's
instance token makes alice's token a child of root's, so revoking root's instance
token signs alice out too.  Mint from a login that outlives the tokens it hands out.
`token -del` prints a row for each token it revokes, and `/sys/audit` holds a
`token_revoke` record for each, naming the token the command named.

### Sample output
<a href="#sample-output"></a>
No sample is recorded for `token`.

### REST endpoint
<a href="#rest-endpoint"></a>
`token` is answered by the process the request arrives at.

Every endpoint below takes these parameters, as URL query parameters:

| Field  | Type     | Default | Comment |
| ------ | -------- | ------- | ------- |
| name   | `string` | ""      | Token id (x2-<id>); empty = all.  The gateway refuses a whole token |
| create | `bool`   |         | (action) Mint a new token for -user |
| del    | `bool`   |         | (action) Revoke the named token |
| user   | `string` |         | Principal the token is for (with -create), or to list |
| perm   | `string` |         | (with -create) Stream verbs the token may use, of rwc; commands check w |
| ttl    | `u32`    | 0       | (with -create) Seconds the token works; 0 = it never expires |

#### GET /api/v1/token
<a href="#get-api-v1-token"></a>

List, mint and revoke the bearer credentials programs sign in with

```bash
curl -s -X GET http://<gateway>:<httpport>/api/v1/token
```

**Response** (`x2rest.Token`):

| Field  | Type     | Default | Comment |
| ------ | -------- | ------- | ------- |
| from   | `string` |         | source process |
| token  | `string` |         | token secret or id |
| user   | `string` |         | principal the token is bound to |
| perm   | `string` |         | Verbs the token may use, empty for every verb its user holds |
| expire | `string` |         | Moment the token stops working, empty when it never does |
