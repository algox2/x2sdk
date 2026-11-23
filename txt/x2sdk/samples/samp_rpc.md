## samp_rpc: an account service over request and reply
<a href="#samp_rpc-an-account-service-over-request-and-reply"></a>
Two cash machines withdraw 80 from an account that holds 100, at the same
moment.  Exactly one of them may succeed.  A service that answers each request
over the connection it arrived on has to lock the account, or the two
withdrawals race.

In samp_rpc both calls land on one request stream, and one reader applies them in
the order the stream holds them.  The first takes the 80 and the second is
refused, with no lock anywhere.  The answers go back on a reply stream, which the
callers read.  The whole service and its client are about 250 lines of C++.  The
options are in the [tool reference](/txt/exe/samp_rpc/README.md).

### Running it
<a href="#running-it"></a>
Start a local X2 ([README](/txt/x2sdk/guides/local.md#starting-a-local-x2)).  Create
the streams, start the service as a userproc, and make two calls.  In the
Docker image a userproc needs a seccomp profile that allows it
([README](/txt/x2sdk/guides/local.md#userprocs-in-docker)).

```bash
x2cli -r <<EOF
path /public/rpc -create -t:dir
path /public/rpc/req /public/rpc/reply /public/rpc/state -create
userproc rpc -t:native-api -create -cmd:'samp_rpc -serve -ckpt_every:2'
EOF
samp_rpc -r -acct:7 -amount:100
samp_rpc -r -acct:7 -amount:-130
```

The second call is refused, and its reply says so:

```
ams.SampRpcReplyMsg  nonce:1791760218351350673  acct:7  amount:100  ok:Y  balance:100  client:cli
ams.SampRpcReplyMsg  nonce:1791760218400435702  acct:7  amount:-130  ok:N  balance:100  client:cli
```

### Three messages make the protocol
<a href="#three-messages-make-the-protocol"></a>
`ams.SampRpcReqMsg` is a call: a nonce, an account, an amount and the client's
name.  `ams.SampRpcReplyMsg` is its answer: the same nonce, account, amount and
client, plus whether the amount moved and the balance after it.
`ams.SampRpcAcctMsg` is one account of the service's snapshot.  Each is a row of
`dmmeta.ctype` with a message type number, so the C++ structs, their printers and
their parsers are generated ([msgschema.md](/txt/x2/msgschema.md)).

### The client opens the reply stream before it calls
<a href="#the-client-opens-the-reply-stream-before-it-calls"></a>
The client is the same program without `-serve`.  Once the gateway accepts it, it
opens both streams:

```c++
inline-command: src_ed -where:name:samp_rpc.AuthOkCb -text
// h_auth_ok hook.  The service resumes from its cut.  The client opens its two streams on the
// first authentication only, since the library reopens held streams after a lost connection.
static void AuthOkCb() {
    if (samp_rpc::_db.cmdline.serve) {
        lib_x2cli::CkptBegin();
    } else if (!lib_x2cli::OpenHeldQ()) {
        samp_rpc::_db.reply_open_id = NextRequestId();
        samp_rpc::_db.req_open_id = NextRequestId();
        lib_x2cli::OpenStream(samp_rpc::_db.reply_open_id, x2::Openmode(x2_Openmode_read), 'A', samp_rpc::_db.cmdline.reply);
        lib_x2cli::OpenStream(samp_rpc::_db.req_open_id, x2::Openmode(x2_Openmode_lane), 'A', samp_rpc::_db.cmdline.req);
    }
}
```

The two open answers may arrive in either order.  The client starts reading the
reply stream at its end, and publishes the call only once both streams are open:

```c++
inline-command: src_ed -where:name:samp_rpc.In_GUOpenStreamResponseMsg -text
// Take the answer MSG to the open of one of the client's two streams, in either order.  The
// reply stream is read from its end, below which no reply to this call can land.  The call
// goes out once both are open.  After a lost connection a second answer for the reply stream
// asks nothing new, and one for the request stream carries the new write handle.
void samp_rpc::In_GUOpenStreamResponseMsg(x2::GUOpenStreamResponseMsg &msg) {
    if (msg.request_id == _db.reply_open_id && !_db.reply_open) {
        _db.reply_open = true;
        lib_x2cli::Fetch(NextRequestId(), msg.stream_id, msg.end_seq, u64(INT64_MAX), x2::FetchFlags());
    } else if (msg.request_id == _db.req_open_id) {
        _db.req_open = true;
        _db.req_id = x2::SeqmsgId(msg.stream_id, algo::SeqType(msg.end_seq));
    }
    if (_db.reply_open && _db.req_open && !_db.sent) {
        SendCall();
    }
}
```

The order is what makes the reply impossible to miss.  The reply is written after
the call is read, the call is published after the reply stream's end was taken,
so the reply lands at or past that end.  `lib_x2cli::Fetch` keeps the read on the
library's books, and sends it again from where it had got to after a lost
connection.

### The service reads calls in the order of the request stream
<a href="#the-service-reads-calls-in-the-order-of-the-request-stream"></a>
The service is a native-api userproc built like
[samp_agg](/txt/x2sdk/samples/samp_agg.md).  Its input is the request stream, and its
state is one balance per account:

```c++
inline-command: src_ed -where:name:samp_rpc.CkptInputCb -text
// h_ckpt_input hook: read record MSG and answer it when it is a call.  The reply carries the
// balance after the call; a withdrawal above the balance is refused with ok:N and changes
// nothing.  A non-call record writes nothing.
static void CkptInputCb(samp_rpc::FDb &db, ams::MsgHeader &msg) {
    ams::SampRpcReqMsg *call = ams::SampRpcReqMsg_Castdown(msg);
    if (call) {
        samp_rpc::FAcct &acct = samp_rpc::ind_acct_GetOrCreate(call->acct);
        i64 balance = acct.balance + call->amount;
        bool ok = balance >= 0;
        if (ok) {
            acct.balance = balance;
        }
        algo::ByteAry &buf = db.msgbuf;
        samp_rpc::SampRpcReplyMsg_FmtByteAry(buf, call->nonce, call->acct, call->amount, ok, acct.balance, ams::client_Getary(*call));
        lib_x2cli::CkptEmit(samp_rpc::_db.c_out, (ams::MsgHeader*)buf.ary_elems);
    }
    u32 every = db.cmdline.ckpt_every;
    u64 pos = lib_x2cli::_db.c_ckpt->c_cur->resume.value;
    if (every > 0 && pos % every == 0) {
        lib_x2cli::CkptNow();
    }
}
```

Every caller's calls reach the service in one order, the order the request stream
holds.  So two withdrawals from one account apply one after the other, and the
reply to each states the balance that the call left.

### The replies share one stream
<a href="#the-replies-share-one-stream"></a>
The service writes every reply to one stream.  A checkpointing client declares
its outputs when it starts, and clients come and go while it runs, so a stream
per client is not available to it.  So every reply names the client and the nonce
of the call it answers, and each client picks its own:

```c++
inline-command: src_ed -where:name:samp_rpc.In_Txnmsg -text
// A record MSG of the reply stream.  The reply naming this client and nonce answers the
// call: print it and end the run.
void samp_rpc::In_Txnmsg(x2::Txnmsg &msg) {
    ind_beg(x2::Txnmsg_payload_curs, payload, msg) {
        ams::SampRpcReplyMsg *reply = ams::SampRpcReplyMsg_Castdown(payload);
        if (reply && reply->nonce == _db.nonce && ams::client_Getary(*reply) == _db.cmdline.client) {
            prlog(*reply);
            algo_lib::ReqExitMainLoop();
        }
    }ind_end;
}
```

One output has a further use.  A reply is a function of the calls before it, so a
restart from a checkpoint writes each reply at the position it took the first
time, and the gateway drops the copy.  No client ever reads a reply twice.

### A restart answers what came in while the service was down
<a href="#a-restart-answers-what-came-in-while-the-service-was-down"></a>
Kill the service and call it.  The call times out, but it is on the request
stream all the same.  Start the service again: it resumes from its last
checkpoint, reads the call, and answers it.

The checkpoint may be older than the last call the service answered.  Then the
restarted service reads that call again, and it starts from the balances the
checkpoint saw, so it computes the same reply.  The reply lands at the position
the first one took, and the gateway drops it.  The `samp_rpc.Smoke` comptest
kills the service one deposit past its checkpoint.  The next balance counts the
deposit once, and the reply stream holds one reply per call.

### The X2 features it uses
<a href="#the-x2-features-it-uses"></a>
| feature                               | in samp_rpc                            | read about it in |
| ------------------------------------- | -------------------------------------- | ---------------- |
| request and reply over streams        | `/public/rpc/req`, `/public/rpc/reply` | this page |
| message types from the schema         | `ams.SampRpc%`                         | [msgschema.md](/txt/x2/msgschema.md) |
| reading a stream from its end         | `lib_x2cli::Fetch` from the open's end | [protocol/x2](/txt/protocol/x2/README.md#fetch) |
| native-api userproc with a checkpoint | `samp_rpc -serve`                      | [checkpoint.md](/txt/x2/checkpoint.md) |
| output at positions it counts         | `CkptEmit`                             | [idempotency.md](/txt/x2/idempotency.md) |

### Making it yours
<a href="#making-it-yours"></a>
- Add an operation.  Give it a field or a message type of its own, and a branch
  in `CkptInputCb`.  The reply type carries whatever the operation answers.
- Wait again for a call that timed out.  Its reply lands once the service runs,
  so read the reply stream from where the first wait began, for the same nonce.
- Serve many clients.  Every client reads every reply, which is fine for a few
  hundred.  Beyond that, split the accounts over several services, each with its
  own request and reply stream.
- Run two services hot-hot.  Add a `-replica` option that sets the checkpoint's
  replica tag, as samp_meng does, and give each service its own cut and snapshot
  stream ([samp_exch](/txt/x2sdk/samples/samp_exch.md#two-matchers-write-one-tape)).
  The replies are a function of the calls, so the cluster keeps one copy of
  each.
