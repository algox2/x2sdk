## lib_otlp - OTLP records of x2gw's route decoded into typed export requests: headers, JSON or protobuf, gzip
<a href="#lib_otlp"></a>
lib_otlp reads the records that x2gw's OTLP route appends to a stream (txt/x2/otlp.md) and the
records a Collector's `kafka` exporter writes to a Kafka topic of the cluster, and builds the
route's records.  A route record is an `x2.HeadersMsg` around an `x2.PbufMsg` of one
export request, inside an `x2.KeyedMsg` keyed by the trace id for a trace record of a keyed
stream; a record an
older gateway wrote holds the body as the client sent it: an
`x2.JsonMsg`, an `x2.PbufMsg`, or an `x2.RawMsg` of a gzip body of either.  A topic record
is an `x2.RawMsg`, or an `x2.NatsRecord` when it carries headers, whose value is one export
request as protobuf or OTLP JSON, under its key and event time.

- `GetRequest` decodes one record, under its key when it is keyed, into `lib_otlp.Otlpreq`: the typed `otlppb` export request
  of the signal, a row of `ssimfile:x2db.otlpsignal`.  A route record's `:path` header names
  the signal (a record with none, which a gateway before `/v1/logs` wrote, is a trace batch).
  A topic record takes the signal the caller sets in `Otlpreq.topic`, and reads its value as
  OTLP JSON when it starts with `{`, else as protobuf; with no topic set it is refused.  It
  reads the record through dispatch `lib_otlp.In` (a headers record, a topic record, or a time
  marker, which holds no batch) and dispatch `lib_otlp.Payload` (a route body: protobuf, JSON,
  or gzip of either).  It inflates a gzip body up to 16 MiB, and refuses a record of another
  kind, a body past 16 MiB (`BatchMax`), plain or inflated, a request that does not decode,
  and a request that holds no resource.
- `TopicSignal` returns the signal of a Kafka topic name: `otlp_spans`, `otlp_logs` and
  `otlp_metrics` (the `kafkatopic` of `ssimfile:x2db.otlpsignal`), or one of them under a user,
  `<user>.otlp_spans`, where the user is letters, digits, `-` and `_`.  A reader of a topic
  stream sets `Otlpreq.topic` from it once.
- `PbufToReq` and `JsonToReq` decode the protobuf or JSON export request of a signal through
  the signal's `toreq` hook and the generated `PbufDecode`, after `JsonToPbuf` for JSON.  A
  single field the
  wire repeats reads as protobuf reads it: a scalar keeps its last value, a message merges, and
  the last member of a oneof wins.  A batch nested past 100 messages, or one whose decode
  reserves past 256 MiB of array capacity for repeated elements, is refused.
- `ReqToJson` prints the request `GetRequest` decoded as one line of OTLP JSON, through
  `PbufToJson`, as `x2read -format:otlp` prints each record.
- `PbufToJson` decodes the export request of a signal into the `otlppb` message amc
  generates from `proto/otlppb/otlp.proto`, and prints it as OTLP JSON through the generated
  `PbufJson`, in proto field order.  A batch nested past 100 messages, one whose decode
  reserves past 256 MiB of array capacity, or one whose JSON passes 16 MiB is refused.
- `JsonToPbuf` reads an OTLP JSON export of a signal into its protobuf through
  `lib_pb::JsonToPbuf`, in one pass with no tree; on its first call it states the request
  messages to lib_pb from the field rows (`ssimfile:dmmeta.fpbuf`, `ssimfile:dmmeta.fpbufjson`,
  `ssimfile:dmmeta.fpbufcase`, `ssimfile:dmmeta.pmaskfld_member`, `ssimfile:dmmeta.fpbufalways`, and
  `ssimfile:pbapidb.fpbufsub`, which `pbapi -proto` writes).  A zero of a field the encoder skips at zero
  writes nothing, as `PbufEncode` writes it, so x2gw stores a JSON
  export as it stores a protobuf one.  JSON past 16 MiB is refused.
- `SplitRequest` splits an export request into requests of at most a byte limit, in order,
  each copying its resource and scope, and gives each request a key.  A trace export the
  caller asks to group (`Split.bytrace`, which x2gw sets for a stream that holds a keyed index)
  splits trace by trace, each request keyed by its trace id as hex; every other request carries
  no key.  A metric that alone passes the limit splits by its data
  points, an item (data point) that alone passes the limit is counted, and a split whose
  requests together pass 16 MiB is refused (`lib_otlp.batch_max` in `Split.error`).
- `SplitRequest` refuses, with `lib_otlp.bad_export` and its offset in `Split.error`, an export
  whose request, resources, scopes, metrics or metric data do not decode at the wire level, or
  whose resources, scopes, items, metric data or data points are not length-delimited, whatever
  a metric's size, so the same bytes refuse at any limit.  It reads each of these levels once,
  through `lib_pb::SplitFields`, and walks into no item but a metric.
- `GetHeader` returns one header of a record's canonical header block.

A reader of an OTLP stream, such as otelch of app-otelch, reads every record through
`GetRequest`, so a protobuf batch and a JSON batch take one path.  omcli and x2bench take the sink setup from lib_otlp (`GetSinkRows`, `AddSinkAcl`,
`FindToken`).

x2gw reads a JSON export through `JsonToPbuf` and splits every export with `SplitRequest`, which
copies each item, and each data point of a metric it splits, as sent.
