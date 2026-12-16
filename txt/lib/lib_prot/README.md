## lib_prot - Library covering all protocols


### Protoset payload schemas
<a href="#protoset-payload-schemas"></a>

A protoset payload schema is a serialized `FileDescriptorSet`.  The namespace `pbdesc`, generated
by pbapi from `proto/pbdesc/descriptor.proto`, holds the part of descriptor.proto a protoset uses;
its codec reads and writes the set.

- `PbmsgProtoset` writes a message stated in lib_pb, and every message it reaches, as one proto3
  file.  A message whose name continues another written message's name nests in it.  A bytes field
  whose JSON form is hex carries x2's field option `hex` (number 50001).
- `ProtosetPbmsg` states, under a scope, the messages a named message reaches, and only those.  A
  field's JSON key is its `json_name`, else its camelCase name.  A oneof member, a proto3 optional
  and every singular field of a file that is not proto3 write their zero, and `PbmsgProtoset`
  gives such a field back as a proto3 optional.  A scope holds one set: the same bytes read again
  state only the messages not stated yet, and other bytes are the named error `protoset_scope`.  It
  checks the whole set before it states anything, and a refused set is a named error that names
  the message and the field: `protoset_decode`, `protoset_twice`, `protoset_nomsg`,
  `protoset_field`, `protoset_type`, `protoset_typename`, `protoset_oneof`, `protoset_name`,
  `protoset_number` or `protoset_json`.
