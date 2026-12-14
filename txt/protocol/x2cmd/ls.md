## ls - Directory entries


### Syntax
<a href="#syntax"></a>
```usage
ls: Directory entries
Usage: ls [-path:]<string> [options]
    OPTION     TYPE    DFLT  COMMENT
    -n                       Show numeric output (default: human-readable)
    -ssim                    Print raw ssim tuples instead of a table
    -help                    Display help and exit; alias -h
    -u                       Use unreliable channel (debugging)
    -count                   Show line count
    -v                       Verbose output
    [path]     string        Pattern (default %)
    -l                       Show each entry's absolute path, message count and size
    -acklevel  int     1     Who answers -l's nmsg and size: 1 the partition's appender, 2 its committers
```

### Description
<a href="#description"></a>

`ls` lists the entries under a path.  The tree holds streams, directories, links
and capabilities, and the flags column says which kind each entry is and what the
caller may do with it.

`-l` adds the absolute path, the message count and the size, which the stream's
holders at `-acklevel` report, also while a writer keeps the stream open.  At 1, the
default, the partition's appender answers: a number shown counts the records the
partition sequenced.  At 2 the committers answer: a number shown is one that every live
committer has stored.  An entry with no holder to ask shows `-` (its row says
`statted:N`): a directory, a `/dev` synthetic, a stream on a RAM partition (a
topology's `rampart`, such as partitions 12-15 of dev4) at `-acklevel:2`, and a stream
whose holders stay silent past the listing's deadline.  `ls <entry>/` takes each
component's end the same way, and a component no holder stated says `statted:N`.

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

| Field    | Type     | Default | Comment |
| -------- | -------- | ------- | ------- |
| path     | `string` |         | Pattern (default %) |
| l        | `bool`   |         | Show each entry's absolute path, message count and size |
| acklevel | `u8`     | 1       | Who answers -l's nmsg and size: 1 the partition's appender, 2 its committers |

#### GET /api/v1/ls
<a href="#get-api-v1-ls"></a>

Directory entries

```bash
curl -s -X GET http://<gateway>:<httpport>/api/v1/ls
```

**Response** (`x2rest.Pathentry`):

| Field   | Type      | Default | Comment |
| ------- | --------- | ------- | ------- |
| from    | `string`  |         | source process (first column for terminal readability) |
| flags   | `string`  |         | type prefix (s/d/l/c) + effective rwc for caller |
| nmsg    | `u64`     |         | Messages stated by the holders at the listing's ack level (-l only) |
| size    | `u64`     |         | Bytes stated by the holders at the listing's ack level (-l only) |
| statted | `bool`    | false   | Y when a holder at the listing's ack level stated nmsg and size |
| path    | `string`  |         | path |
| target  | `string`  |         | link target (trailing column; empty for non-links) |
| owner   | `string`  |         | principal that administers this entry's ACL |
| comment | `Comment` | ""      | path comment (trailing column) |
