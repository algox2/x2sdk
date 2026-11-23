## samp_rpc - Sample request/reply service: an account service over a request and a reply stream
<a href="#samp_rpc"></a>

samp_rpc is an account service and its client in one program.  With `-serve` it
reads calls from the request stream, keeps a balance per account, and writes
one reply per call to the reply stream.  Without `-serve` it makes one call,
waits for the reply, and prints it.

A call names an account and an amount.  A positive amount deposits, a negative
one withdraws, and 0 reads the balance.  The service refuses a withdrawal larger
than the balance: the reply says `ok:N`, and the balance stays.  Every reply
carries the balance after the call.

Run the service as a native-api userproc.  It checkpoints its balances, and a
restart resumes from the last checkpoint and writes the same replies at the
same positions:

```bash
x2cli -r <<EOF
path /public/rpc -create -t:dir
path /public/rpc/req /public/rpc/reply /public/rpc/state -create
userproc rpc -t:native-api -create -cmd:'samp_rpc -serve -ckpt_every:1000'
EOF
samp_rpc -r -acct:7 -amount:100
```

The call prints its reply and exits 0, a refused withdrawal included:

```
ams.SampRpcReplyMsg  nonce:1791760218351350673  acct:7  amount:100  ok:Y  balance:100  client:cli
```

A call that gets no reply within `-timeout` exits 1, and its `samp_rpc.timeout`
line says with `sent:` whether the call went out.  A sent call is on the request
stream, and the service answers it once it runs.  An unsent one never reached
the stream, as when the streams do not exist yet.

### Syntax
<a href="#syntax"></a>
```usage
samp_rpc: Sample request/reply service: an account service over a request and a reply stream
Usage: samp_rpc [options]
    OPTION       TYPE    DFLT                 COMMENT
    -serve                                    Run as the service: read requests, keep balances, write replies
    -req         string  "/public/rpc/req"    Request stream
    -reply       string  "/public/rpc/reply"  Reply stream
    -proc        string  ""                   How this process attaches: <proc_id>, or a key:value list
    -cut         string  "/cut/rpc"           (with -serve) Cut entry the service stands on; a restart resumes from its cut
    -snap        string  "/public/rpc/state"  (with -serve) Stream the service writes its snapshot of balances to
    -ckpt_every  int     0                    (with -serve) Take a checkpoint every N records read; 0 = never
    -client      string  "cli"                Name the call is made under; its reply names it back
    -acct        int     0                    Account to call on
    -amount      int     0                    Amount to move into the account: positive deposits, negative withdraws, 0 asks
    -timeout     double  10.0                 Seconds to wait for the reply
    -gw          string  ""                   X2 gateway address(es), comma-separated (empty: every gateway node)
    -r                                        Authenticate as root
    -tlsconf     string  ""                   TLS configuration to dial the gateway with
    -verbose     flag                         Verbosity level (0..255); alias -v; cumulative
    -debug       flag                         Debug level (0..255); alias -d; cumulative
    -trace       string  ""                   Trace expression: log categories to enable, as category[:filter],...
    -help                                     Print help and exit; alias -h
    -version                                  Print version and exit
    -signature                                Show signatures and exit; alias -sig
```

### Options
<a href="#options"></a>
#### -serve -- Run as the service: read requests, keep balances, write replies
<a href="#-serve"></a>

#### -req -- Request stream
<a href="#-req"></a>

#### -reply -- Reply stream
<a href="#-reply"></a>

#### -proc -- How this process attaches: <proc_id>, or a key:value list
<a href="#-proc"></a>

The value is a comma-separated list of key:value tokens, in which a bare token
is the proc id.  The keys are `id`, `prefix`, `in`, `out`, `nick`, `gw` and
`shadow`.  x2sup sets the option when it runs samp_rpc as a native-api
userproc.

#### -cut -- (with -serve) Cut entry the service stands on; a restart resumes from its cut
<a href="#-cut"></a>

#### -snap -- (with -serve) Stream the service writes its snapshot of balances to
<a href="#-snap"></a>

#### -ckpt_every -- (with -serve) Take a checkpoint every N records read; 0 = never
<a href="#-ckpt_every"></a>

The count takes in every record that the service reads, time markers included.
A checkpoint therefore falls at the same record in every run.

#### -client -- Name the call is made under; its reply names it back
<a href="#-client"></a>

#### -acct -- Account to call on
<a href="#-acct"></a>

#### -amount -- Amount to move into the account: positive deposits, negative withdraws, 0 asks
<a href="#-amount"></a>

#### -timeout -- Seconds to wait for the reply
<a href="#-timeout"></a>

#### -gw -- X2 gateway address(es), comma-separated (empty: every gateway node)
<a href="#-gw"></a>

#### -r -- Authenticate as root
<a href="#-r"></a>

#### -tlsconf -- TLS configuration to dial the gateway with
<a href="#-tlsconf"></a>
