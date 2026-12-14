## lib_pb - Protocol buffer wire format: decode submessages, strings and bytes
<a href="#lib_pb"></a>

lib_pb holds the protobuf wire-format readers and writers that amc's generated `PbufDecode`,
`PbufEncode` and `JsonDecode` call, and a one-pass reader of proto3 JSON:

- `JsonToPbuf` reads a proto3 JSON text into the protobuf of one message, in one pass with no
  `lib_json` tree, through the `lib_json` scan.  A caller first states each field it reads:
  `PbkeyAdd` gives its number and protobuf type, and `PbkeyHex`, `PbkeySub`, `PbkeyOneof` and
  `PbkeyPresent` add its hex form, the message it holds or its repeat, its oneof, and whether
  the encoder writes it at zero; `PbkeyCheck` refuses a message field with no message.  A
  scalar reads as `JsonDecode` reads it, a zero of a field without presence writes nothing,
  a second key of one field refuses the text, and a key of no field is skipped.  lib_otlp
  states the OTLP messages from its schema rows.
