## cd - Change the directory a session's relative paths resolve against


### Syntax
<a href="#syntax"></a>
```usage
cd: Change the directory a session's relative paths resolve against
Usage: cd [-path:]<string>
    OPTION  TYPE    DFLT  COMMENT
    -n                    Show numeric output (default: human-readable)
    -ssim                 Print raw ssim tuples instead of a table
    -help                 Display help and exit; alias -h
    -u                    Use unreliable channel (debugging)
    -count                Show line count
    -v                    Verbose output
    [path]  string        Directory to move to; empty means the caller's home directory
```

### Description
<a href="#description"></a>

`cd` moves the session's working directory, and every later command that takes a
path resolves a relative one against it.  A path with no leading slash is read from
there, so `cd /public` followed by `ls anon` names `/public/anon`.  `cd` with no
path moves to the caller's home directory, or to `/` for a caller who has none.

The directory belongs to the session and dies with it.  That is why `cd` has no
REST endpoint: an HTTP request carries no session that outlives it, so a working
directory set by one request would be gone before the next arrived, and every
request names its paths in full instead.

### Sample output
<a href="#sample-output"></a>
No sample is recorded for `cd`.

### REST endpoint
<a href="#rest-endpoint"></a>
`cd` is answered by every process matching `x2txn-%-0`, narrowed to the office node.

It is reached from x2cli and answers no REST endpoint.
