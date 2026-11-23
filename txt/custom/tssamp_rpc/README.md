## tssamp_rpc - The samp_rpc page: a client that calls the account service, and every account it answers for


### Description
<a href="#description"></a>
The page is a mobile banking app whose bank is the account service that
[samp_rpc](/txt/x2sdk/samples/samp_rpc.md) runs.  It takes an account and an
amount.  Add money writes a call that moves the amount in, Withdraw a call that
moves it out, and Balance a call that moves nothing.  Each call is a
request on `/public/rpc/req` that names the page and a nonce of its own.

samp_rpc answers every call with a reply on `/public/rpc/reply`, in the order
the requests stream holds them.  A withdrawal that would leave the balance
below 0 is refused, and its reply carries the balance it left alone.  The page
reads every reply, whichever client made the call.  So each account shows its
newest balance, and the account's transactions mark the page's own calls.  A call
that waits five seconds for its reply says that the service is not running.

The page holds no code of samp_rpc.  It waits until the Demo script's first
step has made the streams.  Inside x2ui the page writes as principal `ui`, so
that step also grants `ui` write on `/public/rpc/req`.  x2ui serves the build at
`/demo/rpc/`, and the Account service app shows it in its Accounts tile.
[Account service](/txt/x2ui/rpc.md) says what to watch.

### Running it
<a href="#running-it"></a>
The sources are in ts/samp_rpc.  `abt_ts -build` installs the package and
builds `dist/`.  abt builds nothing here, and the namespace carries the
sources' license.

To run the page on its own, serve it against a running cluster, and start
the service in it:

```bash
RPC_GW=127.0.0.1:<httpport> pnpm -C ts/samp_rpc dev
X2INITDIR=<instance> pnpm -C ts/samp_rpc check
```

Open `http://127.0.0.1:5191/`.  The check starts `samp_rpc -serve` as userproc
`rpc`, as root in the instance that X2INITDIR names, unless it runs already, after it
makes the streams and grants `ui` write as the Demo script does.  It
then makes a deposit and an overdraw from the page in a headless Chrome, and a
deposit with samp_rpc's command-line client, and checks the replies and the
balance the page shows.
