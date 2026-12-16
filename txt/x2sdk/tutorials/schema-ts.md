---
order: 25
---

## Typed records in TypeScript
<a href="#typed-records-in-typescript"></a>

The [schema guide](/txt/x2sdk/guides/schema.md) gives a stream's records a
schema from the shell, with `x2write` and `x2read`.  This tutorial does the same
from a TypeScript program built on the `ts/lib_x2cli` client.  The program is
[ts/x2cli/examples/schema.ts](/ts/x2cli/examples/schema.ts), about 300 lines.
It registers an Avro schema on `/sys/schema`, publishes three fills encoded by
it, and reads the stream back as TypeScript values.

An Avro record carries its values and no field names.  Each record names its
schema by an id, and the cluster keeps every schema on the stream `/sys/schema`
under its id.  A reader looks the id up to decode the record.  The id is the
first 16 bytes of the SHA-256 of the schema's kind, name and text
([payload schemas](/txt/x2/msgschema.md)).

### Before you start
<a href="#before-you-start"></a>

You need Node 24 or newer and pnpm, and a local X2 started as
[Tutorial 1](/txt/x2sdk/tutorials/tut01.md) starts one.  Ubuntu's `nodejs`
package is older, so take Node from [nodejs.org](https://nodejs.org) and pnpm
with `npm install -g pnpm`, or run `sudo bin/x2sdk-prereq`, which installs every
toolchain of the SDK.

Writing `/sys/schema` takes a grant that root holds, so get root's token as well as the gateway's
address.  From the top directory, where the tools of the SDK run, get them:

```
$ X2GW=$(x2cfg -gw)
$ ROOT=$(x2cfg -token -user:root)
```

The program creates `/public/fills` at its first login with an `Admin`, as
the chat creates its room, and opens `/sys/schema` once the create ends.  A
create of a stream that exists succeeds, so every run creates it.

Install the client's packages once, in `ts/x2cli`:

```
$ cd ts/x2cli
$ pnpm install
```

### Running it
<a href="#running-it"></a>

Run the program from `ts/x2cli` with `tsx`, which runs TypeScript directly:

```
$ pnpm exec tsx examples/schema.ts --gw $X2GW --token $ROOT
schema 018ba7e9-6d9a-b9ee-c07d-a53dcacaa17f
committed
fill symbol:ACME qty:100 price:12.5
fill symbol:ACME qty:40 price:12.75
fill symbol:INIT qty:7 price:101.25
```

The first line is the schema's id.  It is the id that `x2write -payload:avsc`
prints for the same schema, because both hash the same text.  The program
published the fills once the schema was committed, then printed each fill as it
came back on the stream.  A second run prints the first run's fills before its
own, since it reads the stream from position 0.

`x2read` decodes the same records, because they name a schema `/sys/schema`
holds.  Like every tool of the SDK, it runs from the top directory:

```
$ cd ../..
$ x2read -q -schema:lazy -field:qty /public/fills@0..3
lib_x2cli.Fieldval  kind:int  absent:none  i:100  d:0  str:""
lib_x2cli.Fieldval  kind:int  absent:none  i:40  d:0  str:""
lib_x2cli.Fieldval  kind:int  absent:none  i:7  d:0  str:""
```

### The schema and its id
<a href="#the-schema-and-its-id"></a>

The schema is a string in the program, in the compact JSON that `x2write`
registers.  The id hashes the schema's kind, its name and its text.  An Avro
schema has an empty name, so the hash covers the kind byte, one zero byte and
the text.  Node's `crypto` module computes the SHA-256:

```ts
function SchemaId(text: string): Uint8Array {
  const hash = createHash('sha256');
  hash.update(Uint8Array.of(x2.SchemakindEnum.avsc, 0));
  hash.update(text);
  return new Uint8Array(hash.digest().subarray(0, 16));
}
```

The record that registers the schema is a `KeyedMsg` holding a `SchemaMsg`.  Its
key is the id written as a UUID, which is the key a reader asks `/sys/schema`
for:

```ts
const schema = Frame(x2.SchemaMsg_Encode, new x2.SchemaMsg(new x2.Schemakind(x2.SchemakindEnum.avsc), '', text), 64 + text.length);
return Frame(x2.KeyedMsg_Encode, new x2.KeyedMsg(undefined, undefined, UuidText(id), schema), 64 + schema.length);
```

### Waiting for the commit
<a href="#waiting-for-the-commit"></a>

A reader that meets a record looks up its schema on `/sys/schema`.  If the
schema has not committed yet, the reader finds nothing, and every field of the
record reads as absent.  So the program publishes a fill only once the schema is
committed.

A read with an acklevel delivers a record only once that many nodes hold it,
which is what committed means.  The `authok` event carries the acklevel that the
cluster promises.  So when `/sys/schema` opens, the program reads the stream
from its eof at that acklevel, and publishes the schema at the same eof:

```ts
const flags = new x2.FetchFlags();
flags.acklevel = this.acklevel;
this.fetchSchema = this.must(this.client.read(this.schemaSid, ev.eof, TAIL, flags));
...
this.client.publish(this.schemaSid, ev.eof, this.schemaRec);
```

When the schema comes back on that read, it is committed, and the program opens
the stream of fills.  The chat knows that a message landed the same way, by
reading it back, but it reads records before they commit.

### Encoding and decoding a fill
<a href="#encoding-and-decoding-a-fill"></a>

A record of the schema is an `AvroMsg`: the schema's id, then the Avro binary
body.  The body holds the fields in the schema's order.  A string is its length
and its bytes, an int is a zigzag varint, and a double is 8 bytes little-endian:

```ts
function EncodeFill(f: Fill): Uint8Array {
  const symbol = new TextEncoder().encode(f.symbol);
  const price = new Uint8Array(8);
  new DataView(price.buffer).setFloat64(0, f.price, true);
  return Uint8Array.from([...Varint(symbol.length), ...symbol, ...Varint(f.qty), ...price]);
}
```

The program writes the `AvroMsg` frame itself: the message type, the length, the
16 bytes of the id, then the body.  The generated `AvroMsg` codec takes the body
as text and would encode it as UTF-8, which changes binary bytes.

Reading back, the program checks that a record is an `AvroMsg` naming its own
schema, and `DecodeFill` reverses the encoding into a `Fill`.  A record of
another schema is printed by its id.

The program encodes one record type by hand, which keeps the example free of
dependencies.  A program with many record types would take an Avro library
instead, and keep the id and the commit wait shown here.
