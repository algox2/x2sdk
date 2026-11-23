## Tutorial: typed records in Java
<a href="#tutorial-typed-records-in-java"></a>

The [schema guide](/txt/x2sdk/guides/schema.md) gives a stream's records a
schema from the shell, with `x2write` and `x2read`.  This tutorial does the same
from a Java program built on the `java/x2` client.  The program is
[java/examples/Schema.java](/java/examples/Schema.java), about 400 lines.  It
registers an Avro schema on `/sys/schema`, publishes three fills encoded by it,
and reads the stream back as Java values.

An Avro record carries its values and no field names.  Each record names its
schema by an id, and the cluster keeps every schema on the stream `/sys/schema`
under its id.  A reader looks the id up to decode the record.  The id is the
first 16 bytes of the SHA-256 of the schema's kind, name and text
([payload schemas](/txt/x2/msgschema.md)).

### Before you start
<a href="#before-you-start"></a>

You need a JDK for Java 17 or newer, such as Ubuntu's `openjdk-17-jdk-headless`
package, and a local X2 started as
[Tutorial 1](/txt/x2sdk/tutorials/tut01.md) starts one.  Writing `/sys/schema`
takes a grant that root holds, so get root's token as well as the gateway's address:

```
$ X2GW=$(x2cfg -gw)
$ ROOT=$(x2cfg -token -user:root)
```

The program creates `/public/fills` at its first login with an `x2.Admin`, as
the chat creates its room, and opens `/sys/schema` once the create ends.  A
create of a stream that exists succeeds, so every run creates it.

### Running it
<a href="#running-it"></a>

Compile the client and the example together from the top of the repository,
then run the program:

```
$ javac --release 17 -d build/java java/gen/*.java java/x2/x2cli/*.java java/x2/*.java java/examples/Schema.java
$ java -cp build/java Schema --gw $X2GW --token $ROOT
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
holds:

```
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

```java
MessageDigest sha = MessageDigest.getInstance("SHA-256");
sha.update(new byte[] {(byte) x2.Schemakind.avsc, 0});
byte[] sum = sha.digest(text.getBytes(StandardCharsets.UTF_8));
x2.SchemaId ret = new x2.SchemaId();
ret.value.value = Arrays.copyOf(sum, 16);
```

The record that registers the schema is a `KeyedMsg` holding a `SchemaMsg`.  Its
key is the id written as a UUID, which is the key a reader asks `/sys/schema`
for:

```java
x2.SchemaMsg schema = new x2.SchemaMsg();
schema.kind.value = x2.Schemakind.avsc;
schema.text = text.getBytes(StandardCharsets.UTF_8);
x2.KeyedMsg keyed = new x2.KeyedMsg();
keyed.key = uuidText(id).getBytes(StandardCharsets.UTF_8);
keyed.payload = frame(schema);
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

```java
x2.FetchFlags flags = new x2.FetchFlags();
flags.set_acklevel(acklevel);
check(c, c.fetch(FETCH_SCHEMA, schemaSid, o.eof(), Client.TAIL, flags.value));
...
check(c, c.publish(schemaSid, o.eof(), schemaRec));
```

When the schema comes back on that read, it is committed, and the program opens
the stream of fills.  The chat knows that a message landed the same way, by
reading it back, but it reads records before they commit.

### Encoding and decoding a fill
<a href="#encoding-and-decoding-a-fill"></a>

A record of the schema is an `AvroMsg`: the schema's id, then the Avro binary
body.  The body holds the fields in the schema's order.  A string is its length
and its bytes, an int is a zigzag varint, and a double is 8 bytes little-endian:

```java
byte[] symbol = f.symbol().getBytes(StandardCharsets.UTF_8);
writeLong(b, symbol.length);
b.writeBytes(symbol);
writeLong(b, f.qty());
b.writeBytes(ByteBuffer.allocate(8).order(ByteOrder.LITTLE_ENDIAN).putDouble(f.price()).array());
```

`writeLong` writes an Avro long: the value zigzag-encoded, so a small negative
number stays short, then 7 bits per byte with the high bit set on every byte but
the last.

Reading back, the program checks that a record is an `AvroMsg` naming its own
schema, and `decodeFill` reverses the encoding into a `Fill`.  A record of
another schema is printed by its id.

The program encodes one record type by hand, which keeps the example free of
dependencies.  A program with many record types would take an Avro library
instead, and keep the id and the commit wait shown here.
