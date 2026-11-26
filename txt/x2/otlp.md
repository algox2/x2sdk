## OTLP/HTTP trace and log ingest


### What it is
<a href="#what-it-is"></a>

x2gw takes OpenTelemetry traces and logs over OTLP/HTTP and appends each batch to a stream
without decoding it.  x2gw relays the batch: it checks who sent it and where it goes, and stores the
bytes as they arrived.  The stream's reader takes the OTLP server's role for the data: it
inflates, parses and validates each batch.

### The scenario
<a href="#the-scenario"></a>

Each project's traces go to its own stream.

```
Langfuse SDK, OTel exporter, Claude Code
        |  POST /v1/traces, Basic or Bearer with the project's Langfuse key
      nginx  -- maps the project's Langfuse key to the project's X2 token
        |  POST /v1/traces, Authorization: Bearer <X2 token>
      x2gw   -- appends the batch to /lf/ingest/<project>/sdk
        |
      lfbus  -- reads the stream, inflates, parses, splits by trace
```

- nginx holds the map from each Langfuse key to an X2 token; the clients keep their Langfuse
  configuration.
- The X2 token names the project's X2 user, and that user's sink row names
  `/lf/ingest/<project>/sdk`.
- TODO: lfbus does not exist yet.  Until it does, the stream holds the batches and any X2 reader
  reads them; x2otlp, a userproc of the server tree, sends the batches of one stream per
  user on to an OTLP endpoint.

### Setup
<a href="#setup"></a>

An operator sets up one X2 user per writer.  Run these commands as root in `x2cli`:

```
path /lf/ingest/acme/sdk -create -p
user lf-acme -create
acl /lf/ingest/acme/sdk -addperm:lf-acme:+w
token -create -user:lf-acme -perm:w
```

- `user -create` prints the user's first token; `token -create` mints another.  `-perm:w`
  limits the token to writes.
- The user needs `+w` on the stream.  A user without it is refused with 403.

A sink row maps the user to the stream.  An operator writes it to `/sys/req` as root, and
x2gw applies it as it lands, with no restart:

```
printf 'x2db.otlpsink  principal:lf-acme  stream:/lf/ingest/acme/sdk\n' \
  | x2write -stream:/sys/req -payload:ssim -r
```

The `x2db.otlpheader` rows name the request headers each record keeps.  The tree ships
six:

```
$ acr x2db.otlpheader -field:otlpheader
content-encoding
content-type
user-agent
x-langfuse-ingestion-version
x-langfuse-sdk-name
x-langfuse-sdk-version
```

To keep one more header, write its row the same way, lowercase:

```
printf 'x2db.otlpheader  otlpheader:x-request-id\n' \
  | x2write -stream:/sys/req -payload:ssim -r
```

- A row keeps content-type, content-encoding, user-agent, or a header the HTTP decoder has no
  field for, such as any `x-` header.  A row naming a standard header with a field of its own
  (host, accept-encoding, referer) keeps nothing, and Authorization is never kept.
- WARNING: a row naming a credential header (cookie, x-api-key) stores its value in each
  record, for every reader of the stream.

### Client configuration
<a href="#client-configuration"></a>

Any OTLP/HTTP exporter works with these variables.  Behind nginx, the endpoint is nginx and the
token is the Langfuse key nginx maps.

```
export OTEL_EXPORTER_OTLP_TRACES_ENDPOINT=http://<gw>:<httpport>/v1/traces
export OTEL_EXPORTER_OTLP_LOGS_ENDPOINT=http://<gw>:<httpport>/v1/logs
export OTEL_EXPORTER_OTLP_PROTOCOL=http/protobuf
export OTEL_EXPORTER_OTLP_HEADERS="Authorization=Bearer%20$X2TOKEN"
```

- A trace batch and a log batch of one principal go to the same stream, in the order they
  commit.

- The OTel SDKs read the header value URL-encoded, so the space after `Bearer` is `%20`.
- Claude Code exports with the same variables, once `CLAUDE_CODE_ENABLE_TELEMETRY=1`,
  `CLAUDE_CODE_ENHANCED_TELEMETRY_BETA=1`, `OTEL_TRACES_EXPORTER=otlp` and
  `OTEL_LOGS_EXPORTER=otlp` are set; the setup for a team, and the userproc that sends the
  traces on to Langfuse with the content of the logs, are in the README of x2otlp, a
  userproc of the server tree.

A batch by hand:

```
curl -H "Authorization: Bearer $X2TOKEN" -H 'Content-Type: application/json' \
  -d '{"resourceSpans":[]}' http://<gw>:<httpport>/v1/traces
```

x2gw answers `{}` with status 200 once the record commits.

### The record
<a href="#the-record"></a>

Each batch is one record: an `x2.HeadersMsg` whose payload is the body as received.

| Content-Type             | Content-Encoding   | Payload |
| ------------------------ | ------------------ | ------- |
| `application/x-protobuf` | identity or absent | `x2.PbufMsg` |
| `application/json`       | identity or absent | `x2.JsonMsg` |
| either                   | gzip               | `x2.RawMsg` |

- The `x2.RawMsg` holds the gzip bytes as the client sent them.  Its `content-type` header
  says what they inflate to.
- The header block holds the pair `:path`, the request's path without its query: `/v1/traces`
  or `/v1/logs`, which names the signal.  A record with no `:path`, which a gateway before
  `/v1/logs` wrote, is a trace batch.
- The header block then holds each header the `x2db.otlpheader` rows name and the request
  carries, with a lowercase name, in the canonical block (msgschema.md).

To read the records, and one header of each:

```
x2read /lf/ingest/acme/sdk@..eof
x2read -field:@content-encoding /lf/ingest/acme/sdk@..eof
x2read -field:@:path /lf/ingest/acme/sdk@..eof
x2read -field:@x-langfuse-sdk-name /lf/ingest/acme/sdk@..eof
```

A record read with `x2read` looks like this:

```
x2.HeadersMsg  msglen:155  hdr:\
  "\005\000:path\n\000\000\000/v1/traces\020\000content-encoding\004\000\000\000gzip\014\000content-type ..."  payload:\
  x2.RawMsg  msglen:30  data:"\037\213\010..."
```

### Answers
<a href="#answers"></a>

Each answer is in the request's encoding: an empty `ExportTraceServiceResponse` or
`ExportLogsServiceResponse` on success, a `google.rpc.Status` naming the reason on each error.

| Condition                                                                     | Code | Retry-After | Client retries |
| ----------------------------------------------------------------------------- | ---- | ----------- | -------------- |
| the record committed                                                          | 200  |             | no |
| Content-Type or Content-Encoding x2gw does not take                           | 400  |             | no |
| an Authorization header that is not a bearer                                  | 400  |             | no |
| the token is unknown, revoked or expired                                      | 401  |             | no |
| the user may not write the stream                                             | 403  |             | no |
| the sink's stream takes no OTLP record, as a generative stream or /sys/schema | 403  |             | no |
| no sink row for the user, or anon                                             | 404  |             | no |
| the sink row names no stream                                                  | 404  |             | no |
| a method other than POST                                                      | 405  |             | no |
| the record passes the record limit                                            | 413  |             | no |
| the user's open cap or bound is spent                                         | 429  | 5           | yes |
| the partition is storage held, or the office is down                          | 503  | 5           | yes |
| another session holds the stream for append                                   | 503  | 5           | yes |
| the append's ack did not come in time                                         | 504  |             | yes |

- The bearer 400 and the 401 come from the gateway's sign-in, ahead of the OTLP route, and
  carry no Status.
- A request with no Authorization header runs as anon, so an exporter that lost its header sees
  the 404 naming anon.
- A body past the gateway's message limit is refused before the route: HTTP/1.1 answers a text
  413 and closes the connection, and h2 resets the stream with FLOW_CONTROL_ERROR.
- A gzip body that does not inflate gets 200: x2gw stores it, and the reader judges it.

### Delivery
<a href="#delivery"></a>

x2gw answers 200 after the record commits, so a 200 means the batch is stored.  A 503 or 504
can come for a batch that commits later: the client then retries it, and the stream holds the
batch twice.  A reader treats a batch as at least once.  Langfuse 4 in events_only mode keeps
each span it takes as a row of its own: a second span of the same id adds a row and leaves the
first as it was.

### Limits
<a href="#limits"></a>

- x2gw answers 413 for a body whose size as received, with the kept headers, passes the
  gateway's message limit.  A body past the limit by itself is refused before the route, as
  the answers above say.
- The stream holds each body as received.  A reader that inflates a gzip body caps the output
  at 16 MiB, under the spec's default of 64 MiB, so a reader that parses the batch into a
  tree spends bounded memory; `lib_gzip::Gunzip` takes the cap
  as its `max_out`.

### Spec conformance
<a href="#spec-conformance"></a>

Denominator: OTLP/HTTP, specification 1.x (opentelemetry.io/docs/specs/otlp/#otlphttp).
Each item takes one disposition, as [NATS compatibility](/txt/x2/nats-compat.md) defines them:
S satisfy, ≈ substitute, ↓ report-down, ✗ decline.

| Item                                     | Disp | x2 mapping / note |
| ---------------------------------------- | ---- | ----------------- |
| POST /v1/traces, POST /v1/logs           | S*   | over HTTP/1.1 and h2 |
| application/x-protobuf, application/json | S*   | stored as received |
| Content-Encoding: gzip                   | S*   | stored as received; the reader inflates it |
| 413 on the size after decompression      | ↓    | x2gw judges the size as received; the reader caps the inflated size |
| 413 with a Status                        | ↓    | a body past the message limit gets a text 413 over HTTP/1.1, and a stream reset over h2, which an exporter may resend |
| 400 for data that does not parse         | ↓    | x2gw answers 400 only for Content-Type and Content-Encoding; the reader judges the data |
| partial_success                          | ↓    | never set: x2gw parses nothing, so it rejects no span |
| retryable codes 429, 502, 503, 504       | S*   | 429, 503 and 504; 502 never comes from x2gw |
| Retry-After                              | S*   | on 429 and 503, 5 seconds |
| response in the request's encoding       | S*   | protobuf or JSON, the Status on each error the route answers |
| Status on 400 for a non-bearer, and 401  | ↓    | the sign-in answers these ahead of the route with no Status; an exporter reads the code and does not retry it, so the missing body costs only the message text |
| /v1/metrics                              | ✗    | 404 |
| OTLP/gRPC                                | ✗    | not served |
