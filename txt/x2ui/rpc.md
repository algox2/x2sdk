## Account service - Watching samp_rpc answer calls over X2 streams
<a href="#account-service"></a>

This dashboard shows `samp_rpc`, an account service that answers calls over
X2 streams.  A client writes a request on `/public/rpc/req`.  The service reads
it, applies it to the account and writes a reply on `/public/rpc/reply`.  The
reply names the request it answers, so the client that waits for it picks it out
of every other client's replies.  [samp_rpc](/txt/x2sdk/samples/samp_rpc.md)
walks through the code.

### What to click and what to watch
<a href="#what-to-click-and-what-to-watch"></a>

Sign in as root on the Connect dashboard, then press play on the Demo tile.
Each step types its command into the node shell beside it.

The first steps create the three streams and start the service as a user
process.  The deposit opens a fresh account and puts 100 in it.  The Replies
tile shows `ok:Y  balance:100`.  The next step withdraws 130 from the same
account, more than it holds.  The service refuses it, and the reply says
`ok:N  balance:100`.

The Accounts tile is a mobile banking app, and the service is its bank.  Pick
an account and an amount, and Add money, Withdraw or Balance writes a call.  The
service answers it on the same stream as every other call, so the balance moves,
and a withdrawal past the balance shows as a declined transaction.  The app
shows each account's newest balance, whichever client moved it, and marks the
transactions this tile made.  [tssamp_rpc](/txt/custom/tssamp_rpc/README.md) runs
the page on its own.

The burst makes twenty calls across five accounts.  Watch the Flow tile carry
each request in and each reply out, and the Requests and Replies tiles fill in
step.  The Balances chart draws each account's balance after each reply, and
the Accounts tile shows each account's newest reply.  The last step stops the service.  Its streams stay, so every call and
answer still reads.
