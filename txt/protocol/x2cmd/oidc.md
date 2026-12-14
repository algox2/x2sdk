## oidc - List, create, change and delete the OIDC issuers whose JWTs log users in


### Syntax
<a href="#syntax"></a>
```usage
oidc: List, create, change and delete the OIDC issuers whose JWTs log users in
Usage: oidc [[-name:]<regx>] [options]
    OPTION     TYPE    DFLT  COMMENT
    -n                       Show numeric output (default: human-readable)
    -ssim                    Print raw ssim tuples instead of a table
    -help                    Display help and exit; alias -h
    -u                       Use unreliable channel (debugging)
    -count                   Show line count
    -v                       Verbose output
    [name]     regx    "%"   Issuers to show or change
    -create                  (action) Create the named issuer
    -update                  (action) Set the attributes given beside it on the named issuers
    -del                     (action) Delete the named issuers; refused while a user is bound to one
    -issuer    string  ""    (with -create or -update) Issuer URL a JWT's iss equals
    -audience  string  ""    (with -create or -update) Comma-separated values a JWT's aud names one of
    -claim     string  ""    (with -create or -update) Claim naming the user; sub when -create gives none
    -jwks_url  string  ""    (with -create or -update) Key URL, https or file; - clears: issuer discovery
    -client    string  ""    (with -create or -update) Console client id, one of -audience; - clears
```

### Description
<a href="#description"></a>

An issuer is an OIDC identity provider whose signed JWTs a gateway takes as a
login: as the SASL OAUTHBEARER bearer on the Kafka and native ports, as a NATS
`auth_token`, and as the `Authorization: Bearer` of an HTTP request.  `oidc` lists the
issuers and creates, changes and deletes them.  Each
issuer has a short name, which a user is bound to, and these attributes:

| Attribute | Meaning |
| --------- | ------- |
| issuer    | the URL a JWT's `iss` equals |
| audience  | comma-separated values; a JWT's `aud` must hold one |
| claim     | the claim whose value names the user; `sub` by default |
| jwks_url  | where the signing keys live; empty reads the issuer's discovery document |
| client    | the OAuth client id the console signs in with; empty offers no sign-in |

A JWT logs in the existing user its claim names, and only a user an administrator
bound to the issuer with `user <name> -create -oidc:<oidc>` or `user <name> -update
-oidc:<oidc>`; root and anon are never bound, so a JWT reaches neither.
`user <name> -update -oidc:-` removes the binding.  A change of a user's binding or of
the issuer row's issuer ends the JWT logins the old binding proved, at every gateway,
as a revoke ends a token's logins.  The gateway
checks the JWT's signature (RS256 only) against the issuer's published keys, its
`iss`, `aud`, `exp` (strictly, since the login ends there) and `nbf` (with a
minute's leeway for the issuer's clock); a JWT longer than 8 KB is refused unread.  The login ends at the JWT's `exp`, and the
client logs in again with a new JWT; a Kafka client hears the time left as
`session_lifetime_ms` and authenticates again on its connection.  A bound user gets its
credentials from the issuer, so a login a JWT proved, an administrator's included,
records nothing that would outlive the JWT: it mints no token, sets no password or
SCRAM key, writes no userproc definition, sets no JetStream source or republish, and
creates or binds no user and edits no issuer.  The gateway tells such a login apart
by its user's binding: a bound user logged in by any means other than an X2 token is
held to the same, so an administrator who gives these credentials is one bound to no
issuer.  A Kafka login whose bearer proves nobody is
refused with SASL_AUTHENTICATION_FAILED and the RFC 7628 error
`{"status":"invalid_token"}`.  Binding a user takes `w` on `/sys/cap/user`, and only
root binds a principal that runs looser than the caller; `oidc -update`, which moves
whose JWTs log the bound users in, takes the same of each user bound to the issuer.

Each gateway fetches the issuer's keys itself, over https or from a regular file on
its host (`file://`, which only `-jwks_url` names; a discovery document's `jwks_uri`
is https), at most once a minute: at the first JWT whose `kid` it holds no key for,
which waits for the fetch, and behind the first login after the keys turn an hour old,
which the keys held judge.  A fetch that fails keeps the keys held, so an issuer down for
a while stops no login; a JWKS that answers replaces them, one with no RS256 key leaving
none, and a key the issuer
withdrew stops proving logins within the hour only while its key url answers.  After
`oidc -update` moves the issuer or its `jwks_url`, the keys held prove nothing until
a fetch from the new url reads keys.  A refused login answers bad credentials and
writes an `authentication_failure` audit record naming the reason.

An issuer that names a `client` is offered on the console's sign-in: the gateway lists
it in `uiconfig`, and the console runs the OIDC authorization code flow with PKCE
against the issuer and sends the ID token it gets as its credential.  The ID token
names the client in `aud`, so `client` is one of `audience`, and the issuer is https.  Register the console at
the issuer as a public client with the redirect URI `<console origin>/app/signin`; the
browser reads the issuer's discovery document and token endpoint, so the issuer
answers them to the console's origin (CORS).

`-issuer`, `-audience`, `-claim`, `-jwks_url` and `-client` go with `-create` or
`-update`; `-jwks_url:-` clears the url, so the keys come from the issuer's discovery
again, `-client:-` withdraws the issuer from the console's sign-in, and an `-update`
that sets `-issuer` selects one issuer.
Every edit needs `w` on `/sys/cap/user`, since an issuer proves users, and the
listing needs `r` there.  `-del` removes an issuer only once no user is bound to it.

```
oidc okta -create -issuer:https://example.okta.com/oauth2/default -audience:x2
user collector -create -oidc:okta
oidc okta -update -claim:client_id
oidc okta -update -audience:x2,0oa1console -client:0oa1console
oidc
```

### Sample output
<a href="#sample-output"></a>
No sample is recorded for `oidc`.

### REST endpoint
<a href="#rest-endpoint"></a>
`oidc` is answered by every process matching `x2txn-%-0`, narrowed to the office node.

It is reached from x2cli and answers no REST endpoint.
