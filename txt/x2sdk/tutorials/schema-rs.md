---
order: 24
---

## Typed records in Rust
<a href="#typed-records-in-rust"></a>

The [schema guide](/txt/x2sdk/guides/schema.md) gives a stream's records a
schema from the shell, with `x2write` and `x2read`.  This tutorial does the same
from a Rust program built on the `rs/x2` client.  The program is
[rs/x2/examples/schema.rs](/rs/x2/examples/schema.rs), about 450 lines.  It
registers an Avro schema on `/sys/schema`, publishes three fills encoded by it,
and reads the stream back as Rust values.

An Avro record carries its values and no field names.  Each record names its
schema by an id, and the cluster keeps every schema on the stream `/sys/schema`
under its id.  A reader looks the id up to decode the record.  The id is the
first 16 bytes of the SHA-256 of the schema's kind, name and text
([payload schemas](/txt/x2/msgschema.md)).

### Before you start
<a href="#before-you-start"></a>

You need Rust 1.88 or newer, and a local X2 started as
[Tutorial 1](/txt/x2sdk/tutorials/tut01.md) starts one.  Ubuntu's `cargo`
package is older, so install Rust with [rustup](https://rustup.rs), or run
`sudo bin/x2sdk-prereq`, which installs every toolchain of the SDK.  Writing
`/sys/schema` takes a grant that root holds, so get root's token as well as the gateway's address:

```
$ X2GW=$(x2cfg -gw)
$ ROOT=$(x2cfg -token -user:root)
```

The program creates `/public/fills` at its first login with an `x2::Admin`, as
the chat creates its room, and opens `/sys/schema` once the create ends.  A
create of a stream that exists succeeds, so every run creates it.

### Running it
<a href="#running-it"></a>

Run the example with cargo from the `rs` directory, which holds the workspace.
The first build fetches the `sha2` crate, which the example takes for the hash:

```
$ cd rs
$ cargo run -q --example schema -- --gw $X2GW --token $ROOT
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
$ cd ..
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
the text:

```rust
fn schema_id(text: &str) -> SchemaId {
    let mut hash = Sha256::new();
    hash.update([Schemakind::avsc.value, 0]);
    hash.update(text.as_bytes());
    let mut value = [0u8; 16];
    value.copy_from_slice(&hash.finalize()[..16]);
    SchemaId {
        value: Uuid { value },
    }
}
```

The record that registers the schema is a `KeyedMsg` holding a `SchemaMsg`.  Its
key is the id written as a UUID, which is the key a reader asks `/sys/schema`
for:

```rust
let schema = frame(&SchemaMsg {
    kind: Schemakind::avsc,
    name: b"",
    text: text.as_bytes(),
});
let key = uuid_text(id);
frame(&KeyedMsg {
    key: key.as_bytes(),
    payload: &schema,
    ..KeyedMsg::default()
})
```

### Waiting for the commit
<a href="#waiting-for-the-commit"></a>

A reader that meets a record looks up its schema on `/sys/schema`.  If the
schema has not committed yet, the reader finds nothing, and every field of the
record reads as absent.  So the program publishes a fill only once the schema is
committed.

A read with an acklevel delivers a record only once that many nodes hold it,
which is what committed means.  `AuthOk` carries the acklevel that the cluster
promises.  So when `/sys/schema` opens, the program reads the stream from its eof
at that acklevel, and publishes the schema at the same eof:

```rust
let mut flags = FetchFlags::default();
flags.set_acklevel(self.acklevel);
let id = c.request_id();
self.fetch_schema = Some(id);
if let Err(r) = c.fetch(id, sid, eof, x2::TAIL, flags) {
...
false => c.publish(sid, eof, &self.schema_rec),
```

When the schema comes back on that read, it is committed, and the program opens
the stream of fills.  The chat knows that a message landed the same way, by
reading it back, but it reads records before they commit.

### Encoding and decoding a fill
<a href="#encoding-and-decoding-a-fill"></a>

A record of the schema is an `AvroMsg`: the schema's id, then the Avro binary
body.  The body holds the fields in the schema's order.  A string is its length
and its bytes, an int is a zigzag varint, and a double is 8 bytes little-endian.
`put_varint` writes the zigzag varint that Avro uses:

```rust
fn encode_fill(f: &Fill) -> Vec<u8> {
    let mut b = Vec::new();
    put_varint(&mut b, f.symbol.len() as i64);
    b.extend_from_slice(f.symbol.as_bytes());
    put_varint(&mut b, i64::from(f.qty));
    b.extend_from_slice(&f.price.to_le_bytes());
    b
}
```

Reading back, the program checks that a record is an `AvroMsg` naming its own
schema, and `decode_fill` reverses the encoding into a `Fill`.  A record of
another schema is printed by its id.

The program encodes one record type by hand, which keeps the example's
dependencies down to the hash.  A program with many record types would take an
Avro crate instead, and keep the id and the commit wait shown here.
