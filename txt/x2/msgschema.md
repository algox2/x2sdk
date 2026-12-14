## Payload message types and payload schemas
<a href="#payload-message-types-and-payload-schemas"></a>

A stream processing job reads records and computes something from a field of
each one: sum `qty` over five-minute windows, count orders by `side`.  To do
that it has to decode the messages it reads, and the only thing every message
carries is its header.  So the header's type names the payload's format
exactly, and a job reads a field by path through whatever wraps the payload.
A field that is not there reads as absent, and the job goes on.

This page lists what is supported: each payload type, what reading a field of
it sees, the absent rule, and where payload schemas live.

### The types
<a href="#the-types"></a>

A leaf holds a payload in one format.  A wrapper holds one message, of any type,
plus attributes of its own, so wrappers compose: `KeyedMsg(HeadersMsg(AvroMsg))`
is a keyed record with headers around an Avro body.

| type            | msgtype           | role    | what a field read sees |
| --------------- | ----------------- | ------- | ---------------------- |
| `x2.RawMsg`     | 610               | leaf    | the bytes, at the empty path |
| `x2.TextMsg`    | 666               | leaf    | the UTF-8 text, at the empty path |
| `x2.JsonMsg`    | 667               | leaf    | one JSON value: the members of an object, the elements of an array by index |
| `x2.PbufMsg`    | 668               | leaf    | nothing yet: every field reads as unparsed |
| `x2.AvroMsg`    | 669               | leaf    | the fields of a record, the keys of a map and the elements of an array, by the payload schema the message names |
| app message     | 0x80000000 and up | leaf    | the fields of an app's openacr message, by the layout its number names |
| `x2.KeyedMsg`   | 639               | wrapper | `@key`, then its payload |
| `x2.HeadersMsg` | 670               | wrapper | `@<name>` for each header, then its payload |
| `x2.SchemaMsg`  | 671               | stored  | a payload schema on `/sys/schema`; not a payload |

An `x2.SsimMsg` is a row of the cluster's own tables, and field extraction does
not read it.  An omitted ssim attribute takes the default its ssim schema gives, so "absent"
would mean something different there.

A `JsonMsg` holds one JSON value, not one line of JSONL.  The message frame
already separates one value from the next.

`x2.HeadersMsg` holds its headers in the platform's canonical block: for each
header, a u16 name length, the name, a u32 value length and the value.  The
Kafka, MQTT and NATS front ends write their headers in the same block.  An HTTP
message maps onto it directly.  Each field line is one pair, repeated names and
their order survive, and the body is the wrapped payload.  The start line goes
in leading pseudo-headers, as HTTP/2 writes it: `:method`, `:path`, `:status`.

The OTLP route writes one HeadersMsg per record, holding `:path`, which names the
signal, and the headers `x2db.otlpheader` names but `content-encoding`, since the record
holds the inflated body ([OTLP](/txt/x2/otlp.md)).  A front end
reads a HeadersMsg record as its body, with the block's pairs as the record's headers.

### Reading a field
<a href="#reading-a-field"></a>

A path is a list of components joined by dots.  A component names an object
member or a record field, a map key, or an array index in decimal.  A path that
begins with `@` names an attribute of the nearest wrapper that has it.  Every
other path passes through the wrappers to the leaf.

```bash
x2read -schema:lazy -field:qty '/public/trades@0..eof'        # an Avro or JSON field
x2read -field:@key '/public/trades@0..eof'                     # the key of a keyed record
x2read -field:@traceparent '/public/trades@0..eof'             # a header
x2read -field:fills.0.px '/public/trades@0..eof'               # into an array of records
```

A header name matches without regard to ASCII case, as HTTP and NATS names do,
and a repeated name reads as its first occurrence.

An Avro union is read through to the branch the body took, so `note` on a
`["null","string"]` field reads the string or a null.  A path into a branch the
body did not take reads as missing.  An enum reads as its symbol, and bytes and
fixed read as strings.  A JSON number reads as an int when it is a whole number
that fits in 64 bits, and as a float otherwise.

### The absent rule
<a href="#the-absent-rule"></a>

A field read either returns a value or says it is absent, and says why:

| reason     | when |
| ---------- | ---- |
| `missing`  | no field is at the path, or the body took another union branch |
| `null`     | the field holds a JSON or Avro null |
| `mismatch` | the value is not of the type asked for, or it is an object, array, map or record |
| `unparsed` | the payload does not decode, or no payload schema decodes it |

Each reason counts one in lib_x2cli's trace: `n_field_missing`,
`n_field_null`, `n_field_mismatch` and `n_field_unparsed`.

### Payload schemas on /sys/schema
<a href="#payload-schemas-on-sys-schema"></a>

An Avro body carries no field names, so it decodes only by its payload schema.
An app's openacr message is the same: its bytes say where each field sits only
to a reader that holds its layout.  Every `AvroMsg` and `PbufMsg` names its
payload schema by an `x2.SchemaId`, and an app's message names its layout by its
type number.  The payload schema is stored on `/sys/schema` under its id.  A payload schema is
another thing than the ssim schema, the `dmmeta` tables that describe the
cluster's own messages and tables.

`/sys/schema` is a keyed stream on the root partition, created at genesis with a
keyed index.  Each record is an `x2.KeyedMsg` whose key is the id, printed as a
UUID, around the `x2.SchemaMsg`.  A `SchemaMsg` carries a format, a name and a
text:

| format     | text                                             | name |
| ---------- | ------------------------------------------------ | ---- |
| `avsc`     | an Avro schema in JSON, in canonical text        | empty |
| `protoset` | a serialized protobuf `FileDescriptorSet`        | the message's full name |
| `openacr`  | the type's `gendb.msg` and `gendb.msgfield` rows | the message's ctype |

The canonical text of an Avro schema is its JSON with no whitespace between
tokens, members in the order written.  So a schema written pretty and the same
schema written on one line are one text.  The canonical text of an openacr
layout is the type's `gendb.msg` row, then one `gendb.msgfield` row per field in
ascending order of the field's key, each ended by a newline.  A row is written
as its generated printer writes it, with two spaces between attributes:

```
gendb.msgfield  msgfield:ams.SampMengNewOrderReqMsg/ioc  fldtype:fixed  arg:bool  offset:8  width:1  aux:0
```

`acr` pads its columns to line up, so its output is no canonical text.
`x2write -payload:layout` reads the rows in either form and hashes the
canonical one.

The id is the first 128 bits of SHA-256 over the format's byte, the name, one
zero byte and the text.  Avro's own fingerprint is a 64-bit CRC, which an
adversary can collide, so it is not the id.

A payload schema is immutable because its key is the hash of its value.  A
second write under an id carries the same bytes, and every reader hashes the
text it is handed and refuses one that does not match its key.  The gateway
refuses a write to `/sys/schema` that is not a schema stored under its own id,
and a tombstone, with `Bad message shape`.  So a write that the gateway takes
changes nothing a reader holds.  A write needs no position, so the gateway opens
`/sys/schema` in lane mode only, and no writer can hold the stream against
another.  The one harm left to a writer is a flood of keys, which grows every
reader's registry for good.  So the operator grants w on `/sys/schema` to the
principals that register schemas, as `acl /sys/schema -addperm:<p>:+w` does,
and admins hold it from genesis.  Giving a layout a new type number takes w on
the capability `/sys/cap/appmsg` too, which every admin holds.  `appmsg -create`
on a layout that has a number reports the number to any principal.

### Registering a payload schema
<a href="#registering-a-payload-schema"></a>

A producer registers a payload schema, waits for it to commit, and only then
publishes a record that names its id.  A reader that meets the id can then
always find it.

`x2write -payload:avsc` does all of that for Avro.  Each input line is one Avro
schema in JSON.  x2write stores each under its id, prints the id, and exits once
`/sys/schema` is committed past the last of them, at the cluster's acklevel:

```bash
echo '{"type":"record","name":"Fill","fields":[{"name":"qty","type":"int"}]}' \
  | x2write -r -payload:avsc -printacks:N -in_file:-
x2write.schema  schema:d4ce6c42-9ff6-db3a-15cc-add4fc23d28d
```

A schema kept pretty-printed in a file goes through `jq -c` first, since a line
is one schema.

### Writing Avro records
<a href="#writing-avro-records"></a>

`x2write -payload:avro -avsc:<file>` reads one JSON record per line, encodes
each by the schema in the file, and publishes it as an `x2.AvroMsg` naming that
schema's id.  The id comes from the file's canonical text, so it is the id
`-payload:avsc` registered from the same file.

```bash
printf '{"qty":8}\n{"qty":9}\n' \
  | x2write -payload:avro -avsc:fill.avsc -stream:/public/fills -in_file:-
```

A record is plain JSON.  A record is an object of its fields, an enum is its
symbol, and bytes and fixed are strings.  A union takes the first branch whose
type the JSON value fits, and a field the object leaves out is a null, which
only a union with a null branch accepts.  A line that does not encode is
skipped with `x2write.ignore`, saying why.

### Writing an app's openacr messages
<a href="#writing-an-app-s-openacr-messages"></a>

An app that defines its own messages with openacr numbers each type in the ams
number space.  Nothing stops two apps, or an app and a later X2 release, from
picking the same number.  So the cluster gives each app layout a type number of
its own, from `0x80000000` up, a range that X2's messages and an app's own
numbers lie below.  The app keeps the numbers its build gives its messages.
The client library sends each message with the cluster's number and hands the
app each record with the app's own number, so the app's code changes nothing.
Only the outermost app header is translated, the message inside any X2 wrapper
such as an `x2.KeyedMsg`.  So a layout may not hold a message.  The office
refuses a field whose type is the message itself, or a message or message
header the cluster knows: one of X2's own, or one with a number.  A layout names
a field's type by its ctype alone, so a field of another app message that has
no number reads as a plain struct, and the app keeps such fields out.

`-layout:<file>` names a file of the `gendb.msg` and `gendb.msgfield` rows that
`amc` derives in the app's tree.  `x2write -payload:layout` stores the layout of
each ctype named on an input line on `/sys/schema`, asks the office for its type
number with `appmsg <id> -create`, and prints both:

```bash
acr gendb.msg:ams.SampMengNewOrderReqMsg -report:N > order.ssim
acr gendb.msgfield:ams.SampMengNewOrderReqMsg/% -report:N >> order.ssim
echo ams.SampMengNewOrderReqMsg \
  | x2write -payload:layout -layout:order.ssim -printacks:N -in_file:-
x2write.schema  schema:88a362a7-18a1-d740-702f-3a23d1de1f8c  ctype:ams.SampMengNewOrderReqMsg  type:2147483648
```

A layout keeps its number, so registering it again prints the same one.  The
gateway stores the number's row on `/sys/schema` under `appmsg/<type>`, which is
where a reader looks a number up.

`x2write -payload:openacr` reads one message per line in ssim form, encodes it
by the layout of its ctype, and publishes it with the layout's number.  It asks
for each layout's number before it reads its input.  A field the line leaves out
is zero.  A line that names a field the layout lacks, or a value its field
cannot hold, is skipped with `x2write.ignore`, saying why:

```bash
echo 'ams.SampMengNewOrderReqMsg  qty:5  symbol:AB  user:9' \
  | x2write -payload:openacr -layout:order.ssim -stream:/public/orders -in_file:-
```

A reader that loads payload schemas reads a field of an app's message by name,
as it reads a field of an Avro record.  It finds the layout through the
number's row.  An integer reads as an int, a bool as a bool, an `f32` or `f64`
as a float, and a char array, a padded string or a varlen of char or `u8` as a
string.

An index over a field of an app's message names the field as
`<schemaid>/<field>`.  The gateway fetches the layout from `/sys/schema` and
hands it to the office with the command.  The office refuses a layout
`/sys/schema` lacks or one with no number, and the index reads messages of the
layout's number:

```bash
x2cli <<< "index /public/orders:byuser -create -field:88a362a7-18a1-d740-702f-3a23d1de1f8c/user"
x2read '/public/orders:byuser[9]'
```

### Reading with payload schemas
<a href="#reading-with-payload-schemas"></a>

`x2read -schema:lazy` asks `/sys/schema` for an id the first time a record names
it.  The record is parked until the answer comes, and every later message for
that stream is parked behind it, so the stream's order holds.  The answer
arrives on the same connection, which keeps reading, so the wait lasts about one
round trip.  Other streams are not held, except in an `-inorder` session.  Such
a session reads all its streams as one merged order, so a parked record holds
back every stream, and the whole merge waits.

`-schema:preload` also reads a snapshot of `/sys/schema` at login.  A schema
registered after the snapshot still reaches the reader by its key query, since
nothing orders a schema's arrival on `/sys/schema` against the records that name
it on another stream.  So the snapshot saves round trips and changes no result.

An id `/sys/schema` does not hold is unknown, and since a producer registers
before it publishes, it stays so.  A type number is the one exception.  A key
query through one gateway can miss the number's record that another gateway
has just written, so a record that meets the number a second or more after the
miss asks again.  The reader says `x2read.schema_unknown`,
counts `n_schema_unknown`, and delivers the record with every field absent as
unparsed.  A payload schema whose key is not the id of its own text is refused,
counted in `n_schema_badid`, and its id is unknown.

### What is not supported yet
<a href="#what-is-not-supported-yet"></a>

- Protobuf bodies are not decoded.  A `PbufMsg` names its schema, and its fields
  read as unparsed.
- An Avro schema may nest at most 64 types deep.  A body nests as deep as its
  data, and reading one costs heap only.
- A checkpointing reader does not load payload schemas.
- A reader that loads payload schemas does not see `/sys/schema` itself.  The
  loader keeps every record of that stream to itself, including the records
  that answer the reader's own reads of it.
- The clients in Go, Rust, Python, TypeScript and Java read a field of a JSON
  or Avro body as unparsed.
- A dedup window cannot name a field of an app's openacr message.
- x2read prints an app's message by its number alone; `-field` decodes a field.
- The office refuses a layout field that holds a message it knows; a field of
  an app message with no number passes as a plain struct.
- No front end wraps a foreign payload in these types yet.  A gateway that
  declares a stream's format, and maps an Avro fingerprint to an id, is the next
  step.
