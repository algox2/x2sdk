## lib_otlp - OTLP records of x2gw's route read as OTLP JSON: headers, JSON or protobuf, gzip
<a href="#lib_otlp"></a>
lib_otlp reads the records that x2gw's OTLP route appends to a stream (txt/x2/otlp.md).  A
record is an `x2.HeadersMsg` around the request body as the client sent it: an
`x2.JsonMsg`, an `x2.PbufMsg`, or an `x2.RawMsg` of a gzip body of either.

- `GetBatch` turns one record into its OTLP JSON batch, inflating a gzip body up to
  16 MiB, and refuses a record of another kind, one that does not decode, or a JSON body
  past 16 MiB.
- `PbufToJson` reads an ExportTraceServiceRequest, or an ExportLogsServiceRequest, as its
  OTLP JSON: ids as hex, 64-bit numbers and times as decimal strings, enums as numbers,
  bytes as base64.  `GetBatch` picks the message by the record's `:path` header
  (`/v1/logs` or `/v1/traces`; a record with none is a trace batch).  An attribute value
  nested past 8 levels, or a JSON text past 16 MiB, refuses the batch.
- `GetHeader` returns one header of a record's canonical header block.

x2otlp reads every encoding through `GetBatch`, so a protobuf batch and a JSON batch take
one path.  omcli and x2bench take the sink setup from lib_otlp (`GetSinkRow`, `AddSinkAcl`,
`FindToken`).
