## Reference
<a href="#reference"></a>

The reference pages state facts to look up: every option of a tool, every
command a cluster takes, every message a client and a gateway exchange.  They
assume you know what you are looking for.  Pages marked coming soon are
planned and not written yet.

### Tools
<a href="#tools"></a>

- [The userland tools](/txt/x2sdk/README.md#userland-tools): every tool that
  reaches a cluster as a client.
- [Every tool](/txt/exe/README.md): one reference page per tool.
- [x2cli](/txt/exe/x2cli/README.md): a shell for a cluster, which manages paths,
  streams and ACLs and sends every cluster command.
- [x2read](/txt/exe/x2read/README.md) and [x2write](/txt/exe/x2write/README.md):
  read a stream to stdout and write stdin to a stream.
- [The cluster commands](/txt/protocol/x2cmd/README.md): one page per command
  that `x2cli` sends.

### Client libraries
<a href="#client-libraries"></a>

- [The languages](/txt/x2sdk/reference/languages.md): what each client library
  supports today.
- [lib_x2cli](/txt/lib/lib_x2cli/README.md): the C++ client library, which
  every tool and sample uses.
- [pyx2](/txt/so/pyx2/README.md): the C++ client library loaded into Python.
- [napix2](/txt/so/napix2/README.md): the C++ client library loaded into Node, as
  the package `@algox2/x2`.
- The API of each language's client: [Go](/txt/x2sdk/reference/go.md),
  [Rust](/txt/x2sdk/reference/rs.md), [Python](/txt/x2sdk/reference/py.md),
  [TypeScript](/txt/x2sdk/reference/ts.md) and
  [Java](/txt/x2sdk/reference/java.md).

### Protocol and data model
<a href="#protocol-and-data-model"></a>

- [The client protocol](/txt/protocol/x2/README.md): every message a client and
  a gateway exchange, what answers it and how it fails.
- [Supported protocols](/txt/x2/protocols.md) and
  [NATS compatibility](/txt/x2/nats-compat.md): what Kafka, MQTT, NATS, RESP and
  HTTP clients can do against a gateway.
- [Paths](/txt/x2/path.md), [access control](/txt/x2/acl.md) and
  [alarms](/txt/x2/alarm.md).
- [Fetching records](/txt/protocol/x2/README.md#fetch): what a record carries, its positions and its times.
- [Payload message types and schemas](/txt/x2/msgschema.md): typed records and
  how a reader decodes them.
- [openacr](/txt/openacr/README.md): the toolchain that the C++ in this
  repository is generated and built with.
