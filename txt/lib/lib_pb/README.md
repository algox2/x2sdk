## lib_pb - Protocol buffer wire format: decode submessages, strings and bytes
<a href="#lib_pb"></a>

lib_pb holds the protobuf wire-format readers and writers that amc's generated `PbufDecode`,
`PbufEncode` and `JsonDecode` call, and a one-pass reader of proto3 JSON:

- `JsonToPbuf` reads a proto3 JSON text into the protobuf of one message, in one pass with no
  `lib_json` tree, through the `lib_json` scan.  A caller first states each field it reads:
  `PbkeyAdd` gives its number, its protobuf type (a row of ssimfile:amcdb.pbtype) and its JSON key, and `PbkeyHex`, `PbkeySub`, `PbkeyOneof` and
  `PbkeyPresent` add its hex form, the message it holds or its repeat, its oneof, and whether
  the encoder writes it at zero; `PbkeyCheck` refuses a message field with no message.  A
  scalar reads as `JsonDecode` reads it, a zero of a field without presence writes nothing,
  a second key of one field refuses the text, and a key of no field is skipped.  lib_otlp
  states the OTLP messages from its schema rows.
- `PbreadInit` compiles a path of JSON keys and element indexes (`resourceLogs.0.scopeLogs.0.scope.name`)
  of a stated message into steps, one per field, and `PbreadWireInit` compiles a path of field
  numbers (`1:0.2:0.1.1`) with no message stated; `PathWire` prints a compiled path's numbers.
  `PbufFieldN` reads many compiled paths out of one body: one scan of a message serves every path
  that stands in it, and `PbufField` reads one path.  A read takes what proto3 and amc's generated
  `PbufDecode` take ([Decoding into a record that already holds data](/txt/exe/amc/pbuf.md#decoding-into-a-record-that-already-holds-data)):
  a singular field's last occurrence, the merge of a singular message's occurrences, and the last
  member of a oneof, so it scans each message on its path to the end, and a body cut short reads
  as unparsed.  A list element is settled once the scan passes it, so a read through list elements
  costs the bytes before them.
- lib_prot's `PbmsgProtoset` writes stated messages as a `FileDescriptorSet`, and its
  `ProtosetPbmsg` states the messages of one ([lib_prot](/txt/lib/lib_prot/README.md)).
- `NextField` reads the next field of a message on the wire: its number, its wire type, its
  bytes as sent and its value.  `SplitFields` reads a message once, counting the fields of the
  numbers a caller names and copying the others as sent; it refuses a field that does not decode
  or a named field that is not length-delimited, at its offset.  `Fields_list_curs` walks the
  named fields again from the message, so a split keeps no record per field and its memory
  stays within the size of the message.  lib_prom and lib_otlp split
  requests with it, and otlptraf cuts Kafka parts with it.
