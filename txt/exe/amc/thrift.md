## amc Feature: Thrift compact codec
<a href="#amc-feature-thrift-compact-codec"></a>

Apache Parquet and other formats write their metadata as Thrift structs in the Thrift
compact protocol.  amc reads the Thrift schema of a struct from ssim and generates its
encoder and decoder.  The generated code calls the wire primitives of `lib_thrift`, and
amc checks every field of a struct against its Thrift type before it writes the code.

```ssim
dmmeta.cthrift  ctype:atf_amc.ThriftInner  comment:""

dmmeta.field  field:atf_amc.ThriftInner.x  arg:i32  reftype:Val
  dmmeta.fthrift  field:atf_amc.ThriftInner.x  id:1  thrifttype:i32
dmmeta.field  field:atf_amc.ThriftInner.s  arg:algo.cstring  reftype:Val
  dmmeta.fthrift  field:atf_amc.ThriftInner.s  id:2  thrifttype:string
```

### Ssim inputs
<a href="#ssim-inputs"></a>

**`dmmeta.cthrift  ctype:<T>`** makes ctype `<T>` a Thrift struct, and amc generates its
codec.  A struct with no fields, such as a member of a Parquet `LogicalType` union, gets
its codec from this row alone.

**`dmmeta.fthrift  field:<f>  id:<n>  thrifttype:<t>`** puts field `<f>` on the wire:

| Attribute    | Meaning |
| ------------ | ------- |
| `id`         | The Thrift field id, 1..32767, unique in the struct |
| `thrifttype` | A row of ssimfile:amcdb.thrifttype: the type of the field |

A field with no `fthrift` row stays off the wire.

### Thrift types
<a href="#thrift-types"></a>

Each row of ssimfile:amcdb.thrifttype gives the compact type id of a Thrift type, the C++
arg that the field must have, and the `lib_thrift` functions that read and write it:

| thrifttype | Arg                   | Wire form |
| ---------- | --------------------- | --------- |
| `bool`     | `bool`                | in the field header; one byte as a list element |
| `byte`     | `i8`                  | one byte |
| `i16`      | `i16`                 | zigzag varint |
| `i32`      | `i32`                 | zigzag varint |
| `i64`      | `i64`                 | zigzag varint |
| `double`   | `double`              | 8 bytes, little-endian |
| `string`   | `algo.cstring`        | varint length, then the bytes |
| `binary`   | `algo.ByteAry`        | varint length, then the bytes |
| `enum`     | an fconst `i32 value` | zigzag varint of the value |
| `struct`   | a cthrift ctype       | the fields of the arg, then a stop byte |

A field with reftype `Tary` is a Thrift list, and its `thrifttype` names the type of each
element.  A list writes a header with the element type and the count, then the elements.

### Optional fields and unions
<a href="#optional-fields-and-unions"></a>

A field in a presence mask (ssimfile:dmmeta.pmaskfld) is optional.  The encoder writes the
field only when its present bit is set, and the decoder sets the bit when the field
arrives.  The encoder writes every field outside a presence mask.

A Thrift union is a struct whose fields are all in its presence mask.  The caller sets one
field, and the encoder then writes that field alone.  The decoder sets the bit of the field
that arrives.

### Generated functions
<a href="#generated-functions"></a>

Source: `cpp/amc/thrift.cpp`.

| Tfunc                | Generated function |
| -------------------- | ------------------ |
| `Ctype.ThriftEncode` | `void <T>_ThriftEncode(<T>& parent, algo::ByteAry& buf)` |
| `Ctype.ThriftDecode` | `bool <T>_ThriftDecode(<T>& parent, algo::memptr& buf)` |

- ThriftEncode appends `parent` to `buf`: each `fthrift` field in ctype order, then a stop
  byte.  A field header holds the step from the previous field id when the step is 1..15,
  and the full id after the type byte otherwise.
- ThriftDecode reads `parent` from `buf` up to and including the stop byte, and moves `buf`
  past it.  The bytes that follow the struct stay in `buf`.  The fields can arrive in any
  order.

The decoder skips a field id that the struct does not declare, and a field whose wire type
differs from the declared type.  It skips a value of every compact type, a map and a set
included, within the nesting bound below.  It returns false for bytes that end before the stop byte, a header
with an unknown type or an id outside 1..32767, and a list or map that claims more
elements than the bytes that remain.

A decode merges into `parent`, as the protobuf decoder does
([pbuf](/txt/exe/amc/pbuf.md#decoding-into-a-record-that-already-holds-data)): a
singular field takes the value that arrives, and a list appends its elements.  To decode
independent structs into one record, clear the record first.

Every decode is bounded, with the bounds `algo_lib` keeps for every generated wire
codec, the protobuf codec included: a decode nests at most 100 structs, lists and maps,
and the list elements of one outermost decode reserve at most `wire_alloc_max` bytes
(256 MiB).

### Schema checks
<a href="#schema-checks"></a>

amc checks every `fthrift` row before it generates code, and prints an `amc.thrift_%` line
for each error:

- `amc.thrift_ctype`: the ctype of the field has no `cthrift` row.
- `amc.thrift_id`: the id is outside 1..32767, or another field of the struct has it.
- `amc.thrift_reftype`: the reftype is not `Val`, `Tary` or `Bitfld`.
- `amc.thrift_store`: a singular field has no generated `Set` (a substr, a falias, a
  cppfunc with `set:N`).
- `amc.thrift_arg`: the arg is not the arg of the Thrift type, a `struct` field names a ctype
  with no `cthrift` row, or an `enum` field names a ctype with no fconst `i32 value` field.
- `amc.thrift_base`: the struct has a `Base` field whose arg carries wire fields, which no
  codec writes.

An unknown `thrifttype` stops amc as it reads the row.

### Pitfalls
<a href="#pitfalls"></a>

- **The decoder does not check required fields.**  A struct that arrives without a field
  leaves the field as it was.  Check the fields the caller needs after the decode.
- **A union is not exclusive in the record.**  Two set fields of a union both reach the
  wire.  Set one field of a union.
- **The decoder keeps no unknown field.**  An encode after a decode writes only the fields
  of the schema.

### See also
<a href="#see-also"></a>

- [pbuf](/txt/exe/amc/pbuf.md): the protobuf codec, a sibling
- [Kafka](/txt/exe/amc/kafka.md): the Kafka codec, a sibling
- [Presence masks](/txt/exe/amc/pmask.md)
- Tests: `atf_amc Thrift%` (cpp/atf_amc/thrift.cpp)
- Spec tables: `acr dmmeta.cthrift:%`, `acr dmmeta.fthrift:%`, `acr amcdb.thrifttype:%`
