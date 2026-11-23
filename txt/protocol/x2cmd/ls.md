## ls - Directory entries


### Syntax
<a href="#syntax"></a>
```usage
ls: Directory entries
Usage: ls [-path:]<string>
    OPTION   TYPE    DFLT  COMMENT
    -n                     Show numeric output (default: human-readable)
    -ssim                  Print raw ssim tuples instead of a table
    -help                  Display help and exit; alias -h
    -u                     Use unreliable channel (debugging)
    -count                 Show line count
    -v                     Verbose output
    [path]   string        Pattern (default %)
    -l                     Show each entry's absolute path, message count and size
    -strict                (with -l) Show the count and size that every live committer has committed
```

### Description
<a href="#description"></a>

`ls` lists the entries under a path.  The tree holds streams, directories, links
and capabilities, and the flags column says which kind each entry is and what the
caller may do with it.

`-l` adds the absolute path, the message count and the size.  Those numbers are
recent rather than exact.  With `-strict` a number shown is one that every live
node has committed.

The capability entries under `/sys/cap` are reachable no other way.  Each one names
a privileged operation, and holding write on it is what lets a principal perform
that operation -- so listing that directory is how an operator finds what can be
granted.

### Sample output
<a href="#sample-output"></a>
```
ls /public
from       flags  path            target  owner  comment
x2mon-0-0  srw    /public/anon            root
x2mon-0-0  srw    /public/anon2           root
x2mon-0-0  srw    /public/imdb            root
x2mon-0-0  drwct  /public/synth           root   Rooms of the samp_synth demo; a visitor creates them, as anon or as ui
x2mon-0-0  srw    /public/test-0          root
x2mon-0-0  srw    /public/test-1          root
```

### REST endpoint
<a href="#rest-endpoint"></a>
`ls` is answered by every process matching `x2mon-%`, narrowed to the office node.

Every endpoint below takes these parameters, as URL query parameters:

| Field  | Type     | Default | Comment |
| ------ | -------- | ------- | ------- |
| path   | `string` |         | Pattern (default %) |
| l      | `bool`   |         | Show each entry's absolute path, message count and size |
| strict | `bool`   |         | (with -l) Show the count and size that every live committer has committed |

#### GET /api/v1/ls
<a href="#get-api-v1-ls"></a>

Directory entries

```bash
curl -s -X GET http://<gateway>:<httpport>/api/v1/ls
```

**Response** (`x2rest.Pathname`):

| Field   | Type      | Default | Comment |
| ------- | --------- | ------- | ------- |
| from    | `string`  |         | source process (first column for terminal readability) |
| flags   | `string`  |         | type prefix (s/d/l/c) + effective rwc for caller |
| path    | `string`  |         | path |
| target  | `string`  |         | link target (trailing column; empty for non-links) |
| owner   | `string`  |         | principal that administers this entry's ACL |
| comment | `Comment` | ""      | path comment (trailing column) |
