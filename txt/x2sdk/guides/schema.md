## Adding a schema to a stream
<a href="#adding-a-schema-to-a-stream"></a>

This guide gives a stream's records a schema: you register an Avro schema,
publish records encoded by it, and read their fields back by name.  It uses
`x2write` and `x2read` against a local X2 started as
[Tutorial 1](/txt/x2sdk/tutorials/tut01.md) starts one.

An Avro record carries no field names, only its values.  Each record names its
schema by an id instead, and the cluster keeps every schema on the stream
`/sys/schema` under its id.  A reader looks the id up to decode the record.  The
id is a hash of the schema's text, so a schema never changes once it is
registered ([payload schemas](/txt/x2/msgschema.md)).

### Writing the schema
<a href="#writing-the-schema"></a>

Write the schema in a file, `fill.avsc`:

```json
{
  "type": "record",
  "name": "Fill",
  "fields": [
    {"name": "symbol", "type": "string"},
    {"name": "qty", "type": "int"},
    {"name": "price", "type": "double"}
  ]
}
```

### Registering it
<a href="#registering-it"></a>

`x2write -payload:avsc` registers each schema it reads, one per line, and prints
its id.  It returns once `/sys/schema` holds the schema, so a reader can always
find it.  Writing `/sys/schema` takes a grant that root holds, so pass `-r`.  `jq -c` puts the
pretty file on one line:

```
$ jq -c . fill.avsc | x2write -r -payload:avsc -printacks:N -in_file:-
x2write.schema  schema:018ba7e9-6d9a-b9ee-c07d-a53dcacaa17f
```

Registering the same text again gives the same id, and writes a second,
identical record under that id to `/sys/schema`.  A key read of the id answers
one record, and a read of the stream shows both.

### Publishing records
<a href="#publishing-records"></a>

Create the stream, then publish records with `-payload:avro`.  Each input line
is one record in JSON, and `-avsc` names the schema file to encode it by:

```
$ x2cli <<< "path /public/fills -create"
$ printf '{"symbol":"ACME","qty":100,"price":12.5}\n{"symbol":"ACME","qty":40,"price":12.75}\n' \
    | x2write -payload:avro -avsc:fill.avsc -stream:/public/fills -printacks:N -in_file:-
```

A record that does not fit the schema is skipped, and `x2write` says why:

```
$ printf '{"symbol":"ACME","qty":"many","price":1}\n' \
    | x2write -payload:avro -avsc:fill.avsc -stream:/public/fills -printacks:N -in_file:-
x2write.ignore  msg:'{"symbol":"ACME","qty":"many","price":1}'  comment:"a JSON string does not encode as int"
```

### Reading fields
<a href="#reading-fields"></a>

`-schema:lazy` has `x2read` load each schema the first time a record names it,
and `-field` prints one field of each record by name:

```
$ x2read -q -schema:lazy -field:qty /public/fills@0..2
lib_x2cli.Fieldval  kind:int  absent:none  i:100  d:0  str:""
lib_x2cli.Fieldval  kind:int  absent:none  i:40  d:0  str:""
$ x2read -q -schema:lazy -field:symbol /public/fills@0..1
lib_x2cli.Fieldval  kind:string  absent:none  i:0  d:0  str:ACME
```

The value is in `i` for an integer, `d` for a floating-point number and `str`
for a string.  `absent` says why a field has no value.  A field the schema does
not have reads as `absent:missing`, and without `-schema` every field reads as
`absent:unparsed`, since the reader cannot decode the record.

Without `-field`, `x2read` prints each record as its schema id and its encoded
bytes.

### Looking at the registered schemas
<a href="#looking-at-the-registered-schemas"></a>

`/sys/schema` is an ordinary stream, so read it to see every schema the cluster
holds, each under its id.  The read follows the stream, so stop it with Ctrl-C:

```
$ x2read -q '/sys/schema@0..'
018ba7e9-6d9a-b9ee-c07d-a53dcacaa17f:x2.SchemaMsg  kind:avsc  msglen:150  name:""  text:\
  '{"type":"record","name":"Fill","fields":[{"name":"symbol","type":"string"},{"name":"qty","type":"int"},{"name":"price","type":"double"}]}'
```

### Registering a schema from a program
<a href="#registering-a-schema-from-a-program"></a>

A program registers a schema the way `x2write` does.  It publishes the schema
on `/sys/schema` as root, waits for the schema to commit, and only then
publishes records that name its id.  The tutorial for each language walks
through a program that does this and reads the records back as typed values:
[Go](/txt/x2sdk/tutorials/schema-go.md),
[Rust](/txt/x2sdk/tutorials/schema-rs.md),
[Python](/txt/x2sdk/tutorials/schema_py.md),
[TypeScript](/txt/x2sdk/tutorials/schema-ts.md) and
[Java](/txt/x2sdk/tutorials/schema-java.md).

### Limits today
<a href="#limits-today"></a>

The cluster stores each schema, and a reader decodes records by it.  Nothing
checks a record against its schema when it is published, so only a producer
that encodes by the schema, as `x2write` does, writes records that decode.  An
index reads fields of X2's own message types only, so a stream of Avro records
cannot yet be indexed by a field.  A protobuf record names its schema, but its
fields are not decoded yet.
[Payload message types and schemas](/txt/x2/msgschema.md#what-is-not-supported-yet)
lists the rest.
