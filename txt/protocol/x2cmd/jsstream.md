## jsstream - Purge or delete a JetStream stream, as the NATS API would


### Syntax
<a href="#syntax"></a>
```usage
jsstream: Purge or delete a JetStream stream, as the NATS API would
Usage: jsstream [[-name:]<string>] [options]
    OPTION   TYPE    DFLT  COMMENT
    -n                     Show numeric output (default: human-readable)
    -ssim                  Print raw ssim tuples instead of a table
    -help                  Display help and exit; alias -h
    -u                     Use unreliable channel (debugging)
    -count                 Show line count
    -v                     Verbose output
    [name]   string  ""    JetStream stream the verb acts on, one name
    -purge                 (action) Hide the stream's records, as STREAM.PURGE does
    -del                   (action) Remove the stream and its consumers, as STREAM.DELETE does
    -seq     int     0     (with -purge) Hide the records below this sequence; 0 = all
    -keep    int     0     (with -purge -filter) Keep this many newest records of each subject
    -filter  string  ""    (with -purge) Purge only the subjects this NATS pattern matches
```

### Description
<a href="#description"></a>

A JetStream stream is the stream a NATS client creates with `$JS.API.STREAM.CREATE`
(see [JetStream](/txt/protocol/js/README.md)).  A NATS client empties one with
`$JS.API.STREAM.PURGE` and removes one with `$JS.API.STREAM.DELETE`.  `jsstream`
does the same two things from the command plane, so an operator who sees a stream
in the console can empty or remove it there, without a NATS client and its
credentials.

`jsstream <name> -purge` hides every record of the stream from JetStream readers.
`-seq` hides only the records below that sequence.  `-filter` purges only the
subjects that the NATS pattern matches, and `-keep` then keeps that many of the
newest records of each subject.  These three are the fields of the purge request,
and the gateway refuses the combinations that the API refuses.

`jsstream <name> -del` removes the stream and its consumers, then its anchor entry
`/nats/stream/<name>` and every subject stream below it, records included, as the
caller.  The gateway judges the caller on every entry first, as `path -del -r`
judges it, and the command refuses with the first entry the caller may not remove
(an entry the caller's listing hides goes unnamed), leaving the stream standing.
The office judges the entries again as it removes them; a refusal there, after an
ACL change between the two judgments, goes to `/sys/terminal`.  A stream a
mirror reads refuses the delete, naming the mirror.  A stream created again under
the name starts empty.

Each verb takes one stream name.  The command runs the code that serves the API
request, and judges the caller the way the API judges the client that sent it.
The caller's principal and the verbs that its login token withholds decide both.
A purge needs write on the stream's path, `/nats/stream/<name>`.  A delete needs
the verb that `path -del` needs on that entry, which is create on `/nats/stream`.
A token minted with `-perm:rw` may therefore purge a stream and may not delete
one, on either protocol.  An unsequenced (`-u`) command carries no session, so it
names no caller, and `jsstream` refuses it.

A refused verb answers with the JetStream error that the API would send, as in
`jsstream: JSStreamPurgeFailedF: permission denied: write /nats/stream/ORDERS`.
An accepted verb answers once its change is back on `/sys/cmd`, with one row that
names the stream, the verb, and for a purge the number of messages it hid.

### Sample output
<a href="#sample-output"></a>
No sample is recorded for `jsstream`.

### REST endpoint
<a href="#rest-endpoint"></a>
`jsstream` is answered by every process matching `x2gw-%`, narrowed to the office node.

Every endpoint below takes these parameters, as URL query parameters:

| Field  | Type     | Default | Comment |
| ------ | -------- | ------- | ------- |
| name   | `string` | ""      | JetStream stream the verb acts on, one name |
| purge  | `bool`   | false   | (action) Hide the stream's records, as STREAM.PURGE does |
| del    | `bool`   | false   | (action) Remove the stream and its consumers, as STREAM.DELETE does |
| seq    | `u64`    | 0       | (with -purge) Hide the records below this sequence; 0 = all |
| keep   | `u64`    | 0       | (with -purge -filter) Keep this many newest records of each subject |
| filter | `string` | ""      | (with -purge) Purge only the subjects this NATS pattern matches |

#### POST /api/v1/jsstream
<a href="#post-api-v1-jsstream"></a>

Purge or delete a JetStream stream, as the NATS API would

```bash
curl -s -X POST http://<gateway>:<httpport>/api/v1/jsstream
```

**Response** (`x2rest.Jsstream`):

| Field    | Type     | Default | Comment |
| -------- | -------- | ------- | ------- |
| from     | `string` |         | source process |
| jsstream | `string` |         | JetStream stream name |
| op       | `string` |         | The verb that acted: purge or del |
| purged   | `u64`    | 0       | Messages the purge hid; 0 for a delete |
