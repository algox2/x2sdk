## OTLP ingest


### What it is
<a href="#what-it-is"></a>

x2gw takes OpenTelemetry traces, logs and metrics over OTLP/HTTP and OTLP/gRPC and appends each batch
to a stream.  It checks who sent the batch and where it goes, inflates it, and splits it into
records that each fit the stream's record limit.  The stream's reader parses each record.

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
  reads them.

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

A sink row maps the user to the stream.  Two rows ahead of it declare the stream's dedup
window, which drops the records of a retried export ([Delivery](#delivery)).  An operator
writes the three to `/sys/req` as root, and x2gw applies them as they land, with no restart:

```
printf '%s\n' \
  'x2db.dedup  path:/lf/ingest/acme/sdk  window:00:05:00' \
  'x2db.dedupfld  dedupfld:/lf/ingest/acme/sdk@x2.HeadersMsg/hdr' \
  'x2db.otlpsink  principal:lf-acme  stream:/lf/ingest/acme/sdk' \
  | x2write -stream:/sys/req -payload:ssim -r
```

- `omcli -lf_provision` and x2bench write the same three rows.
- A stream with no window stores each record of a retried export again.

### A tenant's token
<a href="#a-tenant-s-token"></a>

One user, one token and one sink row take a tenant's traces, logs and metrics: the sink row
names a directory, and each export goes to the directory's stream named by its signal.

```
path /otlp/acme/traces -create -p
path /otlp/acme/logs -create
path /otlp/acme/metrics -create
user acme -create
acl /otlp/acme -addperm:acme:+w
token -create -user:acme -perm:w -ttl:7776000
```

```
printf 'x2db.otlpsink  principal:acme  stream:/otlp/acme\n' \
  | x2write -stream:/sys/req -payload:ssim -r
```

- A sink row that names a stream takes every signal into that stream.  One that names a
  directory takes traces into `<dir>/traces`, logs into `<dir>/logs` and metrics into
  `<dir>/metrics`, so each stream, and each Kafka topic linked to it, holds one signal.
- The grant on the directory scopes the token to its streams.  `-ttl` is in seconds.
- To rotate, mint the new token as root, move the senders to it, then revoke the old one with
  `token <id> -del`.  Mint from a root login, never from the old token: a token minted by a
  token is revoked with it.
- `token -del` reaches every gateway through `/sys/cmd`, and each refuses the token's next
  export with 401.

### Kept headers
<a href="#kept-headers"></a>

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

Any OTLP exporter works with these variables.  Behind nginx, the endpoint is nginx and the
token is the Langfuse key nginx maps.

```
export OTEL_EXPORTER_OTLP_TRACES_ENDPOINT=http://<gw>:<httpport>/v1/traces
export OTEL_EXPORTER_OTLP_LOGS_ENDPOINT=http://<gw>:<httpport>/v1/logs
export OTEL_EXPORTER_OTLP_METRICS_ENDPOINT=http://<gw>:<httpport>/v1/metrics
export OTEL_EXPORTER_OTLP_PROTOCOL=http/protobuf
export OTEL_EXPORTER_OTLP_HEADERS="Authorization=Bearer%20$X2TOKEN"
```

Over TLS, the endpoint is the `otlps` port and the CA file is the cluster's:

```
export OTEL_EXPORTER_OTLP_ENDPOINT=https://<gw>:<otlpsport>
export OTEL_EXPORTER_OTLP_CERTIFICATE=<ca.crt>
```

- A trace batch and a log batch of one principal go to the same stream, in the order they
  commit, unless the sink row names a directory.

- The OTel SDKs read the header value URL-encoded, so the space after `Bearer` is `%20`.
- Claude Code exports with the same variables, once `CLAUDE_CODE_ENABLE_TELEMETRY=1`,
  `CLAUDE_CODE_ENHANCED_TELEMETRY_BETA=1`, `OTEL_TRACES_EXPORTER=otlp` and
  `OTEL_LOGS_EXPORTER=otlp` are set; `omcli -lf_provision` makes each staff member's X2 user,
  token and stream /claude/<user>.

A batch by hand:

```
curl -H "Authorization: Bearer $X2TOKEN" -H 'Content-Type: application/json' \
  -d '{"resourceSpans":[]}' http://<gw>:<httpport>/v1/traces
```

x2gw answers `{}` with status 200 once the record commits.

### Ports
<a href="#ports"></a>

The `otlp` port (4318) and the `otlpgrpc` port (4317) each serve OTLP/HTTP and OTLP/gRPC, and
the gateway's HTTP port serves both too.  A gRPC exporter calls `TraceService/Export`,
`LogsService/Export` or `MetricsService/Export` over h2, with `grpc-encoding` gzip or none.  A browser exporter's CORS
preflight (OPTIONS) gets 204 with `Access-Control-Allow-Headers` naming `Authorization`.

The `otlps` port (4319) serves both protocols over TLS, with the certificate of the gateway's
`-tlsconf` row.  TLS is on a port of its own, never on 4317 or 4318, since a gateway port starts
TLS one way: its protocol is a TLS protocol of its own, as `kafkas`, `natss` and every other
secure port is.

### The record
<a href="#the-record"></a>

x2gw inflates a gzip body, up to 16 MiB, reads a JSON export into its protobuf form, and splits
each export into requests that each fit one record, in input order: each copies its resource and
scope and holds as many whole spans, log records or metrics as fit, and a metric that alone
passes the record limit splits into copies of itself that each hold as many of its data points
as fit.  Each record is an `x2.HeadersMsg`
around an `x2.PbufMsg` holding one such request, whatever encoding the export came in.

On a stream whose keyed index keeps history (`-history`), on a partition with an age bound
(`retsec` above 0), a trace export splits trace by trace: each request holds
the spans of one trace, under copies of their resources and scopes, the traces in the order the
export first names each.  Its message goes inside an `x2.KeyedMsg` whose key is the trace id as
32 lowercase hex digits, the form OTLP JSON prints.  A span with no 16-byte trace id goes in a
bare message, as every message of an unindexed stream, log and metric does.  The route packs an
export's messages back to back into records of at most the record limit, so an export costs a
few records however it splits.  A trace reaches a stream as several messages, one or more per
export that carries its spans, so give the senders' directory a keyed index with history and
its partition an age bound, and read every message of a trace by its id.  On any other keyed
stream x2gw stores trace exports unkeyed, counts each export it judges so in `n_otlp_unkeyed`
(before it admits the export, so a refused or re-routed export counts too), and warns once per
stream with `x2gw.otlp_unkeyed`, naming `-history` or `retsec`: a kv without history keeps the
last message of a trace alone, and a trace key on a partition with no age bound never expires,
so the store would grow with every trace it ever took.

```
part /sys/txn/part-1 -update -retsec:86400 -force
index /lf/ingest/acme:kv -create -history
x2read '/lf/ingest/acme/sdk[4bf92f3577b34da6a3ce929d0e0e4736]@'
x2read '/lf/ingest/acme[4bf92f3577b34da6a3ce929d0e0e4736]@' -format:otlp
```

The second read reads the trace from every sender's stream in the directory, and prints each
message as one line of OTLP JSON.

- The header block holds the pair `:path`, the OTLP/HTTP path of the signal's row of
  `x2db.otlpsignal`: `/v1/traces`, `/v1/logs` or `/v1/metrics`, for an export over gRPC too.  A
  record with no `:path`, which a gateway before
  `/v1/logs` wrote, is a trace batch.
- The header block then holds each header the `x2db.otlpheader` rows name and the request
  carries, with a lowercase name, in the canonical block (msgschema.md).  `content-type` names
  the stored body; the record holds no `content-encoding`.
- The header block ends in the pair `:msgid`, 32 hex digits that name the record's message by
  its export and its content ([Delivery](#delivery)).

To read the records, and one header of each:

```
x2read /lf/ingest/acme/sdk@..eof
x2read -field:@:path /lf/ingest/acme/sdk@..eof
x2read -field:@x-langfuse-sdk-name /lf/ingest/acme/sdk@..eof
```

Every front end reads the same records.  A Kafka consumer of the stream's topic receives each
record's protobuf request as the value, a trace record's trace id as the key, and each pair of
its header block but `:path` and `:msgid` as a Kafka header, so
an OpenTelemetry Collector's `kafka` receiver with `encoding: otlp_proto` decodes it.  The
receiver decodes every record of a topic as one signal, so give each signal its own stream: a
sink row that names a directory does ([A tenant's token](#a-tenant-s-token)).

```
echo 'path /topic/acme-sdk -create -linkto:/lf/ingest/acme/sdk' | x2cli
kcat -b <host>:9092 -C -t acme-sdk -f '%h %S\n'
```

### Answers
<a href="#answers"></a>

Each answer is in the request's encoding: the signal's export response
(`ExportTraceServiceResponse`, `ExportLogsServiceResponse`, `ExportMetricsServiceResponse`) on success, a `google.rpc.Status` naming the reason on each error.
A gRPC call gets the same answer as a gRPC status: 400 and 413 are `INVALID_ARGUMENT`, 401
`UNAUTHENTICATED`, 403 `PERMISSION_DENIED`, 404 `NOT_FOUND`, 405 `UNIMPLEMENTED`, 429 and 503
`UNAVAILABLE`, 504 `DEADLINE_EXCEEDED`.

| Condition                                                                          | Code | Retry-After | Client retries |
| ---------------------------------------------------------------------------------- | ---- | ----------- | -------------- |
| every record committed                                                             | 200  |             | no |
| Content-Type or Content-Encoding x2gw does not take                                | 400  |             | no |
| a body that does not inflate within 16 MiB, does not decode, or splits past 16 MiB | 400  |             | no |
| an Authorization header that is not a bearer                                       | 400  |             | no |
| the token is unknown, revoked or expired                                           | 401  |             | no |
| the same past the record limit, or a token new to the gateway                      | 503  | 5           | yes |
| the user may not write the stream                                                  | 403  |             | no |
| the sink's stream takes no OTLP record, as a generative stream or /sys/schema      | 403  |             | no |
| no sink row for the user, or anon                                                  | 404  |             | no |
| the sink row names neither a stream nor a directory holding the signal's stream    | 404  |             | no |
| a method other than POST                                                           | 405  |             | no |
| a JSON body past 1 MiB inflated (otlp_maxjson)                                     | 413  |             | no |
| the user's open cap or bound is spent                                              | 429  | 5           | yes |
| the partition is storage held, or the office is down                               | 503  | 5           | yes |
| another session holds the stream for append                                        | 503  | 5           | yes |
| the gateway's ingest body budget is spent                                          | 503  | 5           | yes |
| an append's ack did not come in time                                               | 504  |             | yes |

- A span, log record or metric data point that alone passes the record limit is left out, and
  the 200 carries `partial_success` with the count rejected and a message naming the bytes the
  split let a message take: the record limit less the record's header block, and less a key's
  room on a stream whose keyed index keeps history.
- An export that holds no resource writes no record, and gets 200 at once.
- A bearer the sign-in refuses on a body past the record limit gets 503, the same answer as a
  token the gateway has not seen yet, so the answer names no token id; the exporter retries
  until its retry time ends, as a small body's 401 would end at once.
- The bearer 400 and the 401 come from the gateway's sign-in, ahead of the OTLP route, and
  carry no Status.
- A request with no Authorization header runs as anon, so an exporter that lost its header sees
  the 404 naming anon.
- A body past 4 MiB, or past the record limit from anon or a principal with no sink row, is
  refused before the route: HTTP/1.1 answers a text 413 and closes the connection, and h2 resets
  the stream with FLOW_CONTROL_ERROR.  A body the gateway's budget refuses, or past the record
  limit from a bearer the gateway does not accept yet, a token new to it among them, gets 503
  with Retry-After over HTTP/1.1 and a REFUSED_STREAM reset over h2, which the client retries;
  the bearer's connection closes.  A gRPC call gets each refusal as its gRPC status.

### Delivery
<a href="#delivery"></a>

x2gw answers 200 after every record of the batch commits, so a 200 means the batch is stored.  A
refusal of any record refuses the batch, and the client sends the whole batch again; a 503 or
504 can also come for records the stream holds.  Each record's header block carries `:msgid`, a
digest of the export's body as sent, seeded by the principal, then a digest of the record's
message, so each header block names one message of one export by its content.  The rows that
declare the sink declare a dedup window of five minutes keyed on the header block, the
OpenTelemetry Collector's default retry span.  The stream's appender drops a retried record
whose block it holds, so a retry adds no record.  A retry that a gateway splits into other
messages, under another record limit or index, stores those messages again.  An exporter
that encodes its retry again sends other bytes, and the stream then holds those records
twice.  So does a kept header
(`x2db.otlpheader`) whose value changes between tries; the shipped headers do not.  Langfuse 4 in
events_only mode keeps each span it takes as a row of its own: a second span of the same id adds
a row and leaves the first as it was.

### Limits
<a href="#limits"></a>

- An OTLP body takes up to 4 MiB as sent and 16 MiB inflated, the inflated cap under the spec's
  default of 64 MiB.  A JSON body takes at most 1 MiB inflated (otlp_maxjson); a larger export
  goes as protobuf.  The gateway holds at most 64 MiB of ingest requests at once, OTLP exports
  and Prometheus remote_write requests ([remote_write](/txt/x2/remote_write.md)) together: a body
  past the record limit as it arrives, each request's body as sent until the request goes, and
  each record from the split until its ack or timeout.
- A record holds at most the stream's record limit (64 KiB less the header reserve), so a reader
  that decodes one record spends bounded memory.

### Spec conformance
<a href="#spec-conformance"></a>

Denominator: OTLP/HTTP and OTLP/gRPC, specification 1.x (opentelemetry.io/docs/specs/otlp).
Each item takes one disposition, as [NATS compatibility](/txt/x2/nats-compat.md) defines them:
S satisfy, ≈ substitute, ↓ report-down, ✗ decline.

| Item                                    | Disp | x2 mapping / note |
| --------------------------------------- | ---- | ----------------- |
| POST /v1/traces, /v1/logs, /v1/metrics  | S*   | over HTTP/1.1 and h2 |
| OTLP/gRPC Export of each signal         | S*   | on every port that serves OTLP |
| ports 4318 and 4317                     | S*   | each serves both protocols |
| TLS                                     | ≈    | on the `otlps` port (4319), which serves both protocols; 4317 and 4318 serve clear text |
| application/x-protobuf                  | S*   | split and stored as protobuf |
| application/json                        | S*   | read into protobuf, split and stored as protobuf; an enum as a number only |
| Content-Encoding and grpc-encoding gzip | S*   | inflated, up to 16 MiB |
| 413 on the size after decompression     | ↓    | a body that inflates past 16 MiB gets 400; JSON past 1 MiB inflated gets 413 |
| 413 with a Status                       | ↓    | a body past 4 MiB gets a text 413 over HTTP/1.1, and a stream reset over h2 |
| 400 for data that does not parse        | S*   | a protobuf or JSON body that does not decode |
| partial_success                         | S*   | counts the items (data points) that alone pass the record limit |
| retryable codes 429, 502, 503, 504      | S*   | 429, 503 and 504; 502 never comes from x2gw |
| Retry-After                             | S*   | on 429 and 503, 5 seconds |
| response in the request's encoding      | S*   | protobuf or JSON, the Status on each error the route answers |
| CORS preflight                          | S*   | 204, Authorization allowed |
| Status on 400 for a non-bearer, and 401 | ↓    | the sign-in answers these ahead of the route with no Status; an exporter reads the code and does not retry it, so the missing body costs only the message text |
