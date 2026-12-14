## samp_cat - Sample app: copy one stream to another verbatim, restartable from eof


### Syntax
<a href="#syntax"></a>
```usage
samp_cat: Sample app: copy one stream to another verbatim, restartable from eof
Usage: samp_cat [options]
    OPTION         TYPE    DFLT    COMMENT
    -in            string  "data"  Input: dir/file (- for stdin), or with -out a stream, name or name@range
    -proc          string  ""      How this process attaches: <proc_id>, or a key:value list
    -flush_batch   int     0       Max messages flushed per step (0=all available)
    -flush_stride  int     1       Flush only every Nth step (>1 paces output behind input)
    -freeze_every  int     0       Freeze for -freeze_ms after every N messages consumed; 0 = never
    -freeze_ms     int     0       Freeze duration in milliseconds
    -out           string  ""      Output stream to copy into; setting it selects native-api mode
    -inc           string  ""      Copy only messages whose printed text contains a match of this regx
    -verbose       flag            Verbosity level (0..255); alias -v; cumulative
    -debug         flag            Debug level (0..255); alias -d; cumulative
    -trace         string  ""      Trace expression: log categories to enable, as category[:filter],...
    -help                          Print help and exit; alias -h
    -version                       Print version and exit
    -signature                     Show signatures and exit; alias -sig
```

### Options
<a href="#options"></a>
#### -in -- Input: dir/file (- for stdin), or with -out a stream, name or name@range
<a href="#-in"></a>

#### -proc -- How this process attaches: <proc_id>, or a key:value list
<a href="#-proc"></a>

The value is a comma-separated list of key:value tokens, in which a bare token
is the proc id.  The keys are `id`, `prefix`, `in`, `out`, `nick`, `gw` and
`shadow`.  x2sup sets the option when it runs samp_cat as a native-api
userproc.

#### -flush_batch -- Max messages flushed per step (0=all available)
<a href="#-flush_batch"></a>

#### -flush_stride -- Flush only every Nth step (>1 paces output behind input)
<a href="#-flush_stride"></a>

#### -freeze_every -- Freeze for -freeze_ms after every N messages consumed; 0 = never
<a href="#-freeze_every"></a>

A freeze puts the whole process to sleep for `-freeze_ms`.  Its input and its
output both stall until it wakes.  In native-api mode a loop turn holds at most
one freeze, so `-freeze_every:1` turns the loop once per message, however many
messages a record or a delivery carries.

#### -freeze_ms -- Freeze duration in milliseconds
<a href="#-freeze_ms"></a>

#### -out -- Output stream to copy into; setting it selects native-api mode
<a href="#-out"></a>

#### -inc -- Copy only messages whose printed text contains a match of this regx
<a href="#-inc"></a>

samp_cat prints each message as `x2read` does without `-hdr`, matches the text with the
regx, and copies a message that holds a match byte for byte.  The regx is SQL-style: `%`
matches any run of characters, `_` any one, `\d`, `\w` and `\s` a digit, word or space
character, and `\` before any other character makes it literal.  A regx that does not
compile ends samp_cat with `samp_cat.bad_inc`.
