## samp_state - Sample stateful userproc: keeps keyed state in lib_rocksdb and checkpoints it
<a href="#samp_state"></a>

samp_state is [samp_ckpt](/txt/exe/samp_ckpt/README.md) with its state in a
local RocksDB through `lib_rocksdb` ([rocksdb-state.md](/txt/x2/rocksdb-state.md)).
Copy it to write a userproc that keeps keyed state in RocksDB.

It gives every input message a key, the hash of its bytes modulo 64, and keeps
two tables:

| table  | kind  | holds |
| ------ | ----- | ----- |
| `key`  | value | per key, the inputs read under it and their chained hash |
| `hist` | map   | every input message, under its key, with its partition position as map key |

The empty key of `key` holds the global count and a hash chained over each
input's newest three `hist` rows and its key's new value.  Every second input
writes that global pair to `-out` as an `ams.SampCkptstate`, the record samp_ckpt
writes.  So two runs over one input agree on the last record only when their
stores agreed at every input.

Run it as a native-api userproc on a local X2
([README](/txt/x2sdk/guides/local.md#starting-a-local-x2)).  The streams and the
userproc are created as root in `x2cli`.  In the Docker image a userproc needs a
seccomp profile that allows it
([README](/txt/x2sdk/guides/local.md#userprocs-in-docker)).

```bash
x2cli -r <<EOF
path /public/statein -create
path /public/stateout -create
path /public/statesnap -create
userproc state -t:native-api -maxrestart:3 -create -cmd:'samp_state -in:/public/statein -out:/public/stateout -cut:/cut/state -snap:/public/statesnap -ckpt_every:500'
EOF
echo x2.SnapReqMsg | x2write -payload:x2msg /public/statein   # take a checkpoint at this input
```

Its log is the supervisor's, `$X2INITDIR/dev1.x2sup-0-0.log`.  It carries one
`lib_rocksdb.snap_take` line per take, with its milliseconds, and one
`lib_rocksdb.snap` line per upload, with the files and the bytes.  Each restore
logs one `lib_rocksdb.restore` line with the files, the bytes and the
milliseconds.

The live store is a directory on the node, `temp/rocksdb/<snap>` under the
supervisor's directory, where `<snap>` is the `-snap` path without its leading
`/`: `temp/rocksdb/public/statesnap` above.  The gateway refuses a second
process that names a live reader's `-snap`, so two readers never share a store.
Twins share `-cut` and `-out`, and each takes a `-snap` of its own and a
distinct `-replica`.  A shadow on the reader's node declares the reader's
`-snap`, so give it a directory of its own with `-statedir`.  The program
wipes the store at every start and deletes it when it exits.

Caveats:

- A checkpoint stops the reader's input only for the take.  The upload runs
  beside the input at up to `-snap_mbps`.
- The store grows with every input, since `hist` keeps every message.
- A snapshot written by a build that declares a table with another kind is
  refused at the restore, and the reader exits.

### Syntax
<a href="#syntax"></a>
```usage
samp_state: Sample stateful userproc: keeps keyed state in lib_rocksdb and checkpoints it
Usage: samp_state [options]
    OPTION       TYPE    DFLT  COMMENT
    -in          string  ""    Input stream to read
    -proc        string  ""    How this process attaches: <proc_id>, or a key:value list
    -out         string  ""    Output stream: one message per two inputs
    -cut         string  ""    Cut entry this reader stands on; its cut is what a restart resumes from
    -ckpt_every  int     0     Take a checkpoint every N inputs read; 0 = never
    -snap        string  ""    Stream this reader writes its snapshot to
    -replica     string  'A'   Append replica tag: distinct tags let twins co-append one output
    -statedir    string  ""    State directory of the store; empty picks temp/rocksdb/<snap>
    -snap_mbps   int     0     Most megabytes a second a snapshot publishes; 0 = lib_x2cli's 100
    -rate_mb     int     0     Cap RocksDB flush and compaction writes, MB/s, for tests; 0 = none
    -verbose     flag          Verbosity level (0..255); alias -v; cumulative
    -debug       flag          Debug level (0..255); alias -d; cumulative
    -trace       string  ""    Trace expression: log categories to enable, as category[:filter],...
    -help                      Print help and exit; alias -h
    -version                   Print version and exit
    -signature                 Show signatures and exit; alias -sig
```

### Options
<a href="#options"></a>
#### -in -- Input stream to read
<a href="#-in"></a>

#### -proc -- How this process attaches: <proc_id>, or a key:value list
<a href="#-proc"></a>

#### -out -- Output stream: one message per two inputs
<a href="#-out"></a>

#### -cut -- Cut entry this reader stands on; its cut is what a restart resumes from
<a href="#-cut"></a>

#### -ckpt_every -- Take a checkpoint every N inputs read; 0 = never
<a href="#-ckpt_every"></a>

#### -snap -- Stream this reader writes its snapshot to
<a href="#-snap"></a>

#### -replica -- Append replica tag: distinct tags let twins co-append one output
<a href="#-replica"></a>

#### -statedir -- State directory of the store; empty picks temp/rocksdb/<snap>
<a href="#-statedir"></a>

#### -snap_mbps -- Most megabytes a second a snapshot publishes; 0 = lib_x2cli's 100
<a href="#-snap_mbps"></a>

#### -rate_mb -- Cap RocksDB flush and compaction writes, MB/s, for tests; 0 = none
<a href="#-rate_mb"></a>
