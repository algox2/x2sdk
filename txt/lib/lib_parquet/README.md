## lib_parquet - Writes Avro bodies to a Parquet file. Reads a Parquet file as JSON rows
<a href="#lib_parquet"></a>

lib_parquet writes Avro bodies of one schema to a Parquet file, one row per
body.  It also reads a Parquet file back as one line of JSON per row.  x2s3
writes its `-format:parquet` objects with it.  x2s3read reads them back as JSON.

### Schema
<a href="#schema"></a>

`FileOpen` maps the types of a lib_avro schema to Parquet nodes.  The root
record is the root group.

| Avro            | Parquet |
| --------------- | ------- |
| record          | group |
| union with null | optional node of the other branch |
| array           | `LIST`: list, then element |
| map             | `MAP`: key_value, then a string key and the value |
| leaf            | a row of `serdedb.pqavtype` |

A row of `serdedb.pqavtype` gives the physical, converted and logical type of
an Avro kind and logicalType.  A logicalType with no row, or an invalid one,
takes the row of the plain kind, as an Avro reader does.  A bytes decimal goes
into the fewest bytes that its precision needs, and a fixed decimal into the
fixed's size, as parquet-avro writes it.  A row with a size takes a fixed of
that size only: a uuid of 16 bytes is a `UUID`, a duration of 12 an `INTERVAL`.
Parquet logical types that Avro has no logicalType for get one of their own in
`serdedb.avlogical`: json, bson, geometry, geography and float16.  Another Avro
reader reads each as its plain kind.  The writer rounds a float16 to the nearest
half, and refuses a finite float that rounds past 65504, the largest half.

```ssim
inline-command: acr serdedb.pqavtype -field pqavtype,pqtype,conv,pqlogical,size
boolean/	BOOLEAN		none	0
bytes/	BYTE_ARRAY		none	0
bytes/bson	BYTE_ARRAY	BSON	BSON	0
bytes/decimal	FIXED_LEN_BYTE_ARRAY	DECIMAL	DECIMAL	0
bytes/geography	BYTE_ARRAY		GEOGRAPHY	0
bytes/geometry	BYTE_ARRAY		GEOMETRY	0
double/	DOUBLE		none	0
enum/	BYTE_ARRAY	ENUM	ENUM	0
fixed/	FIXED_LEN_BYTE_ARRAY		none	0
fixed/decimal	FIXED_LEN_BYTE_ARRAY	DECIMAL	DECIMAL	0
fixed/duration	FIXED_LEN_BYTE_ARRAY	INTERVAL	none	12
fixed/uuid	FIXED_LEN_BYTE_ARRAY		UUID	16
float/	FLOAT		none	0
float/float16	FIXED_LEN_BYTE_ARRAY		FLOAT16	2
int/	INT32		none	0
int/date	INT32	DATE	DATE	0
int/time-millis	INT32		TIME	0
long/	INT64		none	0
long/local-timestamp-micros	INT64		TIMESTAMP	0
long/local-timestamp-millis	INT64		TIMESTAMP	0
long/local-timestamp-nanos	INT64		TIMESTAMP	0
long/time-micros	INT64		TIME	0
long/timestamp-micros	INT64		TIMESTAMP	0
long/timestamp-millis	INT64		TIMESTAMP	0
long/timestamp-nanos	INT64		TIMESTAMP	0
string/	BYTE_ARRAY	UTF8	STRING	0
string/json	BYTE_ARRAY	JSON	JSON	0
```

A logical type names its member of the Thrift union `LogicalType`
(`ssimfile:serdedb.pqlogical`); the writer sets that member, and the reader
matches it, with the unit of a time and the size of a row that has one.  A type
with parameters (a time's unit, a decimal's precision) has a row of
`ssimfile:serdedb.pqlparam`.

```ssim
inline-command: acr serdedb.pqlogical -field pqlogical,member
BSON	parquet.LogicalType.bson
DATE	parquet.LogicalType.date
DECIMAL	parquet.LogicalType.decimal
ENUM	parquet.LogicalType.enumtype
FLOAT16	parquet.LogicalType.float16
GEOGRAPHY	parquet.LogicalType.geography
GEOMETRY	parquet.LogicalType.geometry
JSON	parquet.LogicalType.json
LIST	parquet.LogicalType.list
MAP	parquet.LogicalType.map
STRING	parquet.LogicalType.string
TIME	parquet.LogicalType.time
TIMESTAMP	parquet.LogicalType.timestamp
UUID	parquet.LogicalType.uuid
VARIANT	parquet.LogicalType.variant
none	
```

For a time and a timestamp, the unit's row of `serdedb.timeunit` gives the
Parquet unit, the converted type and the member of the Thrift `TimeUnit`.  A
local timestamp has no converted type, because the converted types of a
timestamp mean UTC.

```ssim
inline-command: acr serdedb.timeunit -field timeunit,timeconv,stampconv,member
			
ms	TIME_MILLIS	TIMESTAMP_MILLIS	parquet.TimeUnit.millis
ns			parquet.TimeUnit.nanos
us	TIME_MICROS	TIMESTAMP_MICROS	parquet.TimeUnit.micros
```

`FileOpen` refuses these schemas, and gives the reason:
- a schema that nests deeper than 64 types, or is recursive;
- a schema of more than 100000 Parquet nodes, or column paths of more than 4 MB;
- a field of type null, or a union other than null and one type;
- a record with no fields;
- a fixed of more than 1 MB;
- a codec with no row of `serdedb.pqcodec`;
- a bloom column that is no column path, or a BOOLEAN column;
- a sorting column past the columns;
- an encrypted file of more than 32768 columns.

### Writing
<a href="#writing"></a>

The caller holds the bytes of the file.  Each call appends to a string, so the
file can go out in parts.
- `FileOpen` adds the text of the schema to the footer as `parquet.avro.schema`.
- `AddRow` decodes one Avro body and shreds it into the column buffers of the
  file, so a row is in memory once.  It refuses a body that does not decode, a
  value with no Parquet form (a decimal of too many digits, a float16 that
  rounds past 65504), and a row of more
  than 64 MB of levels and values.  A refused row is cut back out of the
  columns, and the other rows stay.
- `RowBegin` and `RowEnd` take a row as the events of a walk of its Avro value,
  with no body.  A source that holds its rows in another form, such as the
  columns of a ClickHouse Native block, sends each event with
  `lib_avro::SendEvent`, in the order `lib_avro::WalkBody` sends them for a
  body: begin of the root record, each field and its value, end.  The Avro
  schema of the file still names each type.  Each event must be the one the
  schema allows next, of the node's type: a field out of order, a value of
  another type, a key in an array, or a row that ends before its root record
  closes fails the row with a reason, and `RowEnd` cuts it back.  `AddRow` is
  `RowBegin`, the walk of the body, and `RowEnd`.
- `WriteGroup` writes the rows the column buffers hold as one row group.
  `ByteN` gives the bytes they hold, and `CapN` the bytes they keep allocated.
- `AddKv` adds a key-value pair to the footer.
- `FileClose` writes the footer.

`lib_parquet.Writeopt` holds the choices of the writer, which `FileOpen` takes:

| Field       | Default | Meaning |
| ----------- | ------- | ------- |
| codec       | none    | The codec of every page: a row of `serdedb.pqcodec` |
| level       | 0       | The level of the codec |
| pagesize    | 1 MiB   | Bytes of values in a data page before the next page |
| dictmax     | 1 MiB   | Bytes of distinct values a dictionary page holds at most |
| bloom       |         | Columns with a bloom filter: dotted paths, comma-separated |
| bloomfpp    | 0.01    | The false positive rate of a bloom filter |
| sorting     |         | The SortingColumn rows of each row group |
| encrypt     |         | The cipher of an encrypted file |
| plainfooter | N       | An encrypted file keeps its footer plaintext |
| key         |         | The footer key and the column keys |

A row group holds a column chunk for each column:
- A dictionary page, when the distinct values of the chunk fit `dictmax`.  The
  data pages then hold dictionary indices (RLE_DICTIONARY).  Past `dictmax`, and
  for a boolean, the values are PLAIN.
- Data pages of version 2, each with about `pagesize` bytes of values.  A page
  ends where a row ends.  The levels use the RLE / bit-packed hybrid and stay
  uncompressed; the codec compresses the values.  The page header holds the
  row count, the null count, the CRC-32 of the stored page, and the statistics
  of the page, so a reader skips a page with no inflate.
- A split-block bloom filter (xxHash64) for a column `bloom` names.

Each chunk has statistics: the null count, and the min and max by the sort order
of its type (`serdedb.pqorder`, from `serdedb.pqavtype`).  A float order (a half,
a float or a double) skips NaN.  A `GEOMETRY`, a `GEOGRAPHY` and an `INTERVAL` have
no order, and so no min or max.
A min or max over 4 KiB is left out.  The chunk also has SizeStatistics: the bytes
of its BYTE_ARRAY values and a histogram of each kind of level.

`FileClose` writes the page index before the footer: a ColumnIndex (the min, max
and null count of each page) and an OffsetIndex (where each page is) for each
chunk.  The footer gives the sort order of each column (column_orders).

### Encryption
<a href="#encryption"></a>

lib_parquet reads and writes the Parquet modular encryption.  The caller gives
the keys; lib_parquet has no KMS client.
- The cipher is AES_GCM_V1, which seals each part with AES-GCM, or
  AES_GCM_CTR_V1, which encrypts the page bodies with AES-CTR and seals the
  rest with AES-GCM.  A key has 16, 24 or 32 bytes.
- Each part of an encrypted column is a module: page headers, pages, the
  page index, the bloom filter and the column metadata.  The AAD of a module
  names its file, its type, and its row group, column and page, so a module
  moved to another place fails its tag.
- An encrypted footer ends the file with `PARE`.  A plaintext footer
  (`plainfooter`) ends with `PAR1`, keeps the schema readable, and carries a
  signature under the footer key.  It drops the statistics of each encrypted
  column; the encrypted column metadata holds them.

The writer encrypts every column when `Writeopt.encrypt` names a cipher.  Each
row of `Writeopt.key` gives a key and its key_metadata, the bytes the file holds
for a reader to find the key by: the row with an empty path gives the footer
key, and the row of a column's dotted path gives that column a key of its own.
A column with no row takes the footer key.  The AAD prefix of the cipher's
parameters goes into the file AAD; with supply_aad_prefix, the file leaves it
out, and the reader must supply it.

The reader asks the caller's key hook, `lib_parquet::h_key_Set2`, for each key:
a `lib_parquet.Keyctx` gives the column's dotted path, empty for the footer, and
the key_metadata of the file, and the hook fills in the key, and for the
footer, the AAD prefix.  With no hook, or no key, the reader refuses an
encrypted footer and each encrypted column.  A row group with an encrypted
column thus prints no row: the read fails with the error of that column.  A
file with a plaintext footer and only plaintext columns reads whole.  It refuses a footer whose signature fails,
and a module whose tag fails, which a wrong key or AAD prefix gives.

The CRC-32 of a page is of the page module the file stores.  pyarrow reads the
files lib_parquet writes, and lib_parquet reads pyarrow's; the key_metadata is
whatever the caller gives, as pyarrow's KMS JSON.  An encrypted file holds at
most 32768 row groups, columns and pages of a chunk, the ordinals the AAD holds.
The writer refuses a schema of more columns, and a row for a row group past the
last; a chunk's pages grow so that it has at most 32768 of them.

### Reading
<a href="#reading"></a>

`ReadJson` reads a file and prints each row as one line of JSON, in the form
lib_avro prints an Avro body.
- It maps the schema of the footer to the nodes whose levels decode the pages,
  and to an Avro schema, in one walk.  The nodes keep the footer's elements, so
  each form of the specification decodes by its own levels.
- A `LIST` group is an array.  Its repeated child is the item when it is a leaf
  (a two-level list), or a group of more than one field, or a group named
  `array` or `<list>_tuple`; else the one child of the repeated group is the
  item.  A repeated field outside a `LIST` or a `MAP` is a required array of
  itself.  A repeated group with no fields refuses.
- A `MAP` group, or a group of the legacy converted type `MAP_KEY_VALUE`, is a
  map, whatever the names of its key and value.  The key must be a required
  `BYTE_ARRAY` column.  A key-value group that holds the key alone, a set of
  keys, is a map of nulls.
- A leaf maps by its logical type to the row of `serdedb.pqavtype` that the
  writer writes.  Every other form maps by its row of `serdedb.pqconv`, keyed by
  the physical type and the converted type the annotation equals:
  - the converted type of an old writer, with no logical type;
  - an `INTEGER`: 8 and 16 bits, and a signed 32, read as an int; an unsigned
    32 and a signed 64 read as a long; an unsigned 64 reads as a decimal of 20
    digits;
  - a `DECIMAL` on an `INT32` or an `INT64` (Spark's form) or on a `BYTE_ARRAY`
    (parquet-avro's form);
  - `INT96`, the timestamp of old Spark and Impala writers, which reads as a
    local timestamp in ns.
- Each optional node is a union of null and its type, an `ENUM` column is a
  string, and a decimal is bytes.
- When the footer holds the key `parquet.avro.schema`, the reader takes that
  Avro schema, and the nodes must read as it: the names, the repetitions, the
  Avro type of each leaf, a decimal's scale and precision, and a fixed's size.
  The reader names the first element that differs.
- It refuses a form with no row of `serdedb.pqavtype` or `serdedb.pqconv` (a
  `TIME` in ns), and names the column by its path.  It refuses a column chunk
  whose `file_path` names another file.
- It refuses an enum value that is no symbol of the Avro enum, and names the
  column.
- A `VARIANT` group is a record of its children as the file holds them, a
  shredded `typed_value` too.
- It refuses a `GEOMETRY` or `GEOGRAPHY` in a CRS other than `OGC:CRS84` or on
  edges other than spherical.
- It deletes the Avro schema it loaded at the end of the file, so a run over
  many files holds no schema past its file.
- It assembles each row from the levels and values of its columns into the
  events of a lib_avro walk, and the lib_avro printer prints them.
- It decodes a dictionary page and data pages of version 1 and 2, with the
  CRC checked where the header has one.
- `serdedb.pqcodec` lists the codecs it inflates: UNCOMPRESSED, SNAPPY, GZIP,
  LZ4, LZ4_RAW and ZSTD.  Each names the codec of [lib_gzip](/txt/lib/lib_gzip/README.md)
  that does the work.  It refuses LZO and BROTLI by name.
- `serdedb.pqencoding` lists the encodings it decodes: each encoding of the
  specification.  Each turns the values of a page into PLAIN values.
- It reads RLE levels, and the deprecated BIT_PACKED levels.
- It refuses a row group whose row count leaves levels or values of a column
  unused.
- The pages and the JSON each take at most the byte limit of the caller.  The
  print checks each value against the limit before it prints it, so a long
  string stops the read before it takes memory.  The row that may pass the
  limit is cut from the output, and the read fails there, naming the row.

`GetKv` reads one key of the footer.

### Metadata
<a href="#metadata"></a>

The footer and the page headers are structs of parquet.thrift in the Thrift
compact protocol.  Protocol ns `parquet` declares them as ctypes, and amc
generates their codec ([Thrift](/txt/exe/amc/thrift.md)).  The writer fills a
`parquet::FileMetaData` and the `parquet::SchemaElement` of each node.  The
reader decodes the same structs.

### Tests
<a href="#tests"></a>

pyarrow is the reference.  `test/lib_parquet/gen.py` writes a pyarrow fixture of
each feature into the tree: each codec, each encoding, pages of version 1 and 2,
dictionaries, page checksums, the page index, bloom filters, lists of the legacy
element name, INT96, UUID, JSON, FLOAT16, GEOMETRY, GEOGRAPHY, and both
ciphers of encryption.  Next to them it writes the rows pyarrow reads back, as
lib_avro prints them.
- `lib_parquet.Fixture` reads each fixture and compares its rows with pyarrow's,
  and refuses BROTLI and a GEOMETRY of another CRS by name.
- `lib_parquet.FixtureIndex` decodes pyarrow's page index and bloom filters,
  and checks them against the pages and the values of each chunk.
- `lib_parquet.Fixture` also writes the fixture rows with lib_parquet to
  `temp/atf_unit.lib_parquet_rows.parquet`.  `gen.py check` reads that file with
  pyarrow, and checks its rows, the statistics of each chunk against the ones
  pyarrow writes, the page index and the bloom filter.

pyarrow writes no ENUM, BSON, INTERVAL or VARIANT, and no list of two levels:
`lib_parquet.Extension` and `lib_parquet.Legacy` write those forms with
lib_parquet and read them back.
