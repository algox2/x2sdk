## read - Read stream@range on the client connection


### Syntax
<a href="#syntax"></a>
```usage
read: Read stream@range on the client connection
Usage: read [-stream:]<string> [options]
    OPTION    TYPE    DFLT  COMMENT
    -n                      Show numeric output (default: human-readable)
    -ssim                   Print raw ssim tuples instead of a table
    -help                   Display help and exit; alias -h
    -u                      Use unreliable channel (debugging)
    -count                  Show line count
    -v                      Verbose output
    [stream]  string        Stream@range to read (or name pattern with -stop)
    -q                      Quiet: print only the read.report summary, not message data
    -bg                     Background: return the prompt while the fetch keeps streaming
    -stop                   Close background reads whose stream name matches the pattern
    -inc      string  ""    Print only records whose printed text contains a match of this regx
```

### Description
<a href="#description"></a>

`read` fetches a range of messages from a stream and prints them.  It is answered
by x2cli itself rather than by the cluster: the client opens the stream over its
own connection, which is the same path `x2read` takes without spawning a second
process.

The argument is a stream and a range, written `<stream>@<range>` -- `/public/anon@5`
for one message, `/public/anon@0..eof` for a bounded run, `/public/anon@-10..` for
the last ten.  A range with a trailing `..` follows the stream and does not end
until Ctrl-C.  A wildcard in the name fetches each matching stream in turn.

The argument may also be a key address, which reads a stream's records by key
in key order: `/public/kv[orders:17]` for one key, `/public/kv[a]..[m]` for the
keys from `a` up to `m`, and `/public/kv[]` for every key.  The read pages
through a key range until it ends.  [x2read](/txt/exe/x2read/README.md#key-addresses)
describes the grammar.

`-bg` returns the prompt while the fetch keeps running, so a follow can sit
alongside ordinary commands, and `read <pattern> -stop` closes the background reads
whose stream matches.  The client's `-showlog` option is one of these background
reads, of `/sys/log-%`.

There is no REST endpoint because the verb runs on the client.  A caller reading a
stream over HTTP sends a GET to `/api/v1/stream/<name>` instead, which returns a
bounded range as JSON lines.  See [x2rest](/txt/protocol/x2rest/README.md).

### Sample output
<a href="#sample-output"></a>
No sample is recorded for `read`.

### REST endpoint
<a href="#rest-endpoint"></a>
`read` is answered by every process matching `x2cli-0-0`.

It is reached from x2cli and answers no REST endpoint.
