## samp_ckpt - Sample reading userproc: checkpoints its state and resumes from it


### Syntax
<a href="#syntax"></a>
```usage
samp_ckpt: Sample reading userproc: checkpoints its state and resumes from it
Usage: samp_ckpt [options]
    OPTION         TYPE    DFLT  COMMENT
    -in            string  ""    Input stream to read
    -proc          string  ""    How this process attaches: <proc_id>, or a key:value list
    -out           string  ""    Output stream: one message per two inputs
    -cut           string  ""    Cut entry this reader stands on; its cut is what a restart resumes from
    -ckpt_every    int     0     Take a checkpoint every N inputs read; 0 = never
    -freeze_every  int     0     Pause after every N inputs read, so a test can kill mid-stream; 0 = never
    -freeze_ms     int     0     Pause duration in milliseconds
    -snap          string  ""    Stream this reader writes its snapshot to
    -acklevel      int     0     Acklevel the input is read at; 0 is the cluster's promise, below it speculates
    -replica       string  'A'   Append replica tag: distinct tags let twins co-append one output and state
    -verbose       flag          Verbosity level (0..255); alias -v; cumulative
    -debug         flag          Debug level (0..255); alias -d; cumulative
    -trace         string  ""    Trace expression: log categories to enable, as category[:filter],...
    -help                        Print help and exit; alias -h
    -version                     Print version and exit
    -signature                   Show signatures and exit; alias -sig
```

### Options
<a href="#options"></a>
#### -in -- Input stream to read
<a href="#-in"></a>

#### -proc -- How this process attaches: <proc_id>, or a key:value list
<a href="#-proc"></a>

The value is a comma-separated list of key:value tokens, in which a bare token
is the proc id.  The keys are `id`, `prefix`, `in`, `out`, `nick`, `gw` and
`shadow`.  x2sup sets the option when it runs samp_ckpt as a native-api
userproc.

#### -out -- Output stream: one message per two inputs
<a href="#-out"></a>

#### -cut -- Cut entry this reader stands on; its cut is what a restart resumes from
<a href="#-cut"></a>

#### -ckpt_every -- Take a checkpoint every N inputs read; 0 = never
<a href="#-ckpt_every"></a>

#### -freeze_every -- Pause after every N inputs read, so a test can kill mid-stream; 0 = never
<a href="#-freeze_every"></a>

#### -freeze_ms -- Pause duration in milliseconds
<a href="#-freeze_ms"></a>

#### -snap -- Stream this reader writes its snapshot to
<a href="#-snap"></a>

#### -acklevel -- Acklevel the input is read at; 0 is the cluster's promise, below it speculates
<a href="#-acklevel"></a>

#### -replica -- Append replica tag: distinct tags let twins co-append one output and state
<a href="#-replica"></a>
