## Prometheus remote_write ingest


### What it is
<a href="#what-it-is"></a>

x2gw takes Prometheus remote_write 1.0 at `POST /api/v1/write` and appends each request to a
stream, so a Prometheus server or agent writes to X2 with no Collector or Alloy between them.
The route is the [OTLP ingest](/txt/x2/otlp.md) route with another body: the same sign-in,
sink rows, dedup window and answers once every record commits.  x2gw inflates the Snappy
body and splits it by series into records that each fit the stream's record limit; each
record holds a `prometheus.WriteRequest` (`proto/prompb/remote_write.proto`), and nothing
converts to OTLP.  The stream's reader decodes each record.

### Setup
<a href="#setup"></a>

An operator sets up one X2 user per writer, as for OTLP.  Run these commands as root in `x2cli`:

```
path /prom/acme -create -p
user prom-acme -create
acl /prom/acme -addperm:prom-acme:+w
token -create -user:prom-acme -perm:w
```

A sink row maps the user to the stream, behind the two rows of its dedup window, which drops
the records of a retried request ([Delivery](#delivery)).  An operator writes the three to
`/sys/req` as root:

```
printf '%s\n' \
  'x2db.dedup  path:/prom/acme  window:00:05:00' \
  'x2db.dedupfld  dedupfld:/prom/acme@x2.HeadersMsg/hdr' \
  'x2db.otlpsink  principal:prom-acme  stream:/prom/acme' \
  | x2write -stream:/sys/req -payload:ssim -r
```

- The sink row is the user's one `x2db.otlpsink` row, which OTLP exports of the user take too.
  A row that names a stream takes remote_write and every OTLP signal into that stream.
- A user without `+w` on the stream is refused with 403.

### A tenant's token
<a href="#a-tenant-s-token"></a>

A sink row that names a directory sends remote_write to the directory's stream `prometheus`,
beside `traces`, `logs` and `metrics` for OTLP, so one user and one token take a tenant's
Prometheus metrics and OTLP signals, each into a stream of its own:

```
path /otlp/acme/prometheus -create -p
path /otlp/acme/metrics -create
user acme -create
acl /otlp/acme -addperm:acme:+w
token -create -user:acme -perm:w -ttl:7776000
```

```
printf 'x2db.otlpsink  principal:acme  stream:/otlp/acme\n' \
  | x2write -stream:/sys/req -payload:ssim -r
```

Rotate a token as for OTLP ([A tenant's token](/txt/x2/otlp.md#a-tenant-s-token)).

### Prometheus configuration
<a href="#prometheus-configuration"></a>

```yaml
remote_write:
  - url: http://<gw>:<httpport>/api/v1/write
    authorization:
      credentials_file: /etc/prometheus/x2.token
```

- Any port that serves the gateway's HTTP routes takes the path: the HTTP port, and the `otlp`
  (4318), `otlpgrpc` (4317) and `otlps` (4319) ports.  Over TLS, set `tls_config.ca_file` to the
  cluster's CA.
- Leave `protobuf_message` at its default, `prometheus.WriteRequest`.  x2gw answers the 2.0
  message, `io.prometheus.write.v2.Request`, with 415, and Prometheus drops a batch answered 415
  and does not fall back to 1.0.
- Leave `queue_config.retry_on_http_429` as it is: x2gw answers 503, never 429, to every
  condition worth a retry ([Answers](#answers)).
- [otlptraf](/txt/exe/otlptraf/README.md#remote-write) sends what Prometheus sends, for tests and
  loads, under a `prom://` URL.

### The record
<a href="#the-record"></a>

x2gw inflates the one Snappy block of the body, up to 16 MiB, and splits the
`prometheus.WriteRequest` into requests that each fit one record, in input order.  Each
request holds whole series, each as sent, byte for byte; a series that alone passes the record
limit splits into copies of its labels that each hold as many of its samples, exemplars and
histograms as fit.  A request of metadata entries, which Prometheus 1.0 sends on its own every
`metadata_config.send_interval`, splits the same way and stores as metadata alone.  Each record
is an `x2.HeadersMsg` around an `x2.PbufMsg` holding one such request.

- The header block holds the pair `:path`, `/api/v1/write`.
- It then holds each header the `x2db.otlpheader` rows name and the request carries
  ([Kept headers](/txt/x2/otlp.md#kept-headers)).  `content-type` is
  `application/x-protobuf;proto=prometheus.WriteRequest`, the stored body; the record holds no
  `content-encoding`.
- It ends in the pair `:msgid`, which names the record's message by its request and content.

```
x2read -field:@:path /prom/acme@..eof
echo 'path /topic/prom-acme -create -linkto:/prom/acme' | x2cli
kcat -b <host>:9092 -C -t prom-acme -f '%h %S\n'
```

A Kafka consumer of the stream's topic receives each record's `WriteRequest` as the value and
each pair of its header block as a header.

### Answers
<a href="#answers"></a>

A success has no body; every refusal carries one line of text, which Prometheus logs.

| Condition                                       | Code | Retry-After | Prometheus retries |
| ----------------------------------------------- | ---- | ----------- | ------------------ |
| every record committed                          | 204  |             | no |
| an entry alone passes the record limit          | 400  |             | no |
| a body that does not inflate or decode          | 400  |             | no |
| the token is unknown, revoked or expired        | 401  |             | no |
| the user may not write the stream               | 403  |             | no |
| no sink row for the user, or no stream there    | 404  |             | no |
| a method other than POST                        | 405  |             | no |
| a Content-Type other than 1.0's                 | 415  |             | no |
| a Content-Encoding other than snappy            | 415  |             | no |
| the user's open cap or bound is spent           | 503  | 5           | yes |
| a storage or stream hold, or the office is down | 503  | 5           | yes |
| the gateway's ingest body budget is spent       | 503  | 5           | yes |
| an append's ack did not come in time            | 504  |             | yes |

- An entry is a sample, exemplar or histogram, a series with none of them, or a metadata entry:
  each one the split leaves out (`lib_prom::SplitRequest`).  The 400 names how many there are
  and the bytes the split let a record's message take: the record limit less the record's
  header block, on any stream, since the split keys no message.  The
  request's other series are stored, as remote_write 1.0 lets a receiver ingest the valid
  samples.
- A body that does not inflate is no Snappy block within 16 MiB; one that does not decode is
  no `prometheus.WriteRequest`.
- A 403 also comes for a sink stream that takes no ingest record, such as `/sys/schema`.  A 404
  also comes for anon, which no sink row names.
- A request with no Content-Encoding gets 415 too: remote_write 1.0 sends snappy alone.
- A 503 also comes for a token new to the gateway on a body past the record limit, as for
  OTLP.
- The 1.0 content types are `application/x-protobuf` and
  `application/x-protobuf;proto=prometheus.WriteRequest`.  A 415 to a content type carries
  `Accept: application/x-protobuf;proto=prometheus.WriteRequest`, and one to an encoding
  `Accept-Encoding: snappy`.
- Where OTLP answers 429, remote_write gets 503: Prometheus retries a 429 only under
  `queue_config.retry_on_http_429`, which is off by default, and drops the batch otherwise.
- The 401, and a 400 for an Authorization header that is no bearer, come from the gateway's
  sign-in, ahead of the route.

### Delivery
<a href="#delivery"></a>

x2gw answers 204 after every record of the request commits, so a 204 means the request is
stored.  A refusal of any record refuses the request, and Prometheus sends it again on a 5xx;
a 503 or 504 can also come for records the stream holds.  Prometheus retries with the same
bytes, so each record's `:msgid` repeats and the dedup window drops the records the stream
holds already.  A retry under `queue_config.sample_age_limit` drops old samples and sends other
bytes, which store again.

### Limits
<a href="#limits"></a>

- A body takes up to 4 MiB as sent and 16 MiB inflated, and shares the gateway's 64 MiB budget of
  ingest requests with OTLP ([Limits](/txt/x2/otlp.md#limits)).
- A record holds at most the stream's record limit (64 KiB less the header reserve).

### Spec conformance
<a href="#spec-conformance"></a>

Denominator: Prometheus Remote-Write 1.0 (prometheus.io/docs/specs/prw/remote_write_spec), and
the 2.0 specification's rules for a 1.x receiver.  Dispositions as
[NATS compatibility](/txt/x2/nats-compat.md) defines them: S satisfy, ≈ substitute, ↓
report-down, ✗ decline.

| Item                                         | Disp | x2 mapping / note |
| -------------------------------------------- | ---- | ----------------- |
| POST of a Snappy prometheus.WriteRequest     | S*   | stored as WriteRequests split by series |
| 2xx on success                               | S*   | 204 with no body |
| 400 with a readable message for invalid data | S*   | a body that does not inflate or decode, entries past the record limit |
| 5xx for a retryable failure                  | S*   | 503 with Retry-After, 504 |
| 415 to a content type or encoding not taken  | S*   | with Accept or Accept-Encoding |
| io.prometheus.write.v2.Request               | ✗    | 415 |
| metadata, exemplars, native histograms       | S*   | stored as sent |
