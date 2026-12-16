---
icon: shield
---

## Licensing
<a href="#licensing"></a>

The X2 SDK is open source under the Apache License 2.0.  The X2 server is
licensed under the AlgoX2 Evaluation License 1.0 for evaluation and testing,
and under a proprietary commercial license from AlgoX2 for any other use.

### What each license covers
<a href="#what-each-license-covers"></a>

| what                                       | license |
| ------------------------------------------ | ------- |
| this repository: the SDK's source          | [Apache-2.0](/LICENSE), with [NOTICE](/NOTICE) |
| the `x2sdk` tarball: the SDK, built        | Apache-2.0 |
| the `x2-server` tarball and image          | [AlgoX2 Evaluation License 1.0](/LICENSE-server.md) |
| the `x2-ui` tarball and image              | the page is Apache-2.0; `x2ui` and `x2cfg`, which serve it, are under the AlgoX2 Evaluation License 1.0 |
| the `x2sdk-full` tarball and `x2sdk` image | the SDK is Apache-2.0; the server binaries in it are under the AlgoX2 Evaluation License 1.0 |

Each tarball that holds server binaries carries `LICENSE-server.md` at its top,
and each image says its licenses in the label `org.opencontainers.image.licenses`.

The Apache license covers what you build from the SDK: the client libraries you
vendor into your app, the samples you copy and the programs you write.  It does
not depend on the server's license.  An app that talks to an X2 server, through
the client libraries or through a Kafka or NATS client, stays yours under
whatever license you choose.

### Running the server
<a href="#running-the-server"></a>

The AlgoX2 Evaluation License lets anyone, a company included, run the server
free of charge to evaluate and test it, and copy it as that needs.  It does not
allow use on live data, and it does not let you change the server or
distribute it.  [LICENSE-server.md](/LICENSE-server.md) gives its exact terms.

Any other use of the server, such as running it in production or in a
product, needs a commercial license from AlgoX2.  Contact us at
https://algox2.com/contact.

### What comes next
<a href="#what-comes-next"></a>

We are still exploring how to license the server.  Open-sourcing it, or a
more permissive license, is part of that, and we welcome your feedback on it.
