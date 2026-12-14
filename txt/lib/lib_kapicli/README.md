## lib_kapicli - Kafka client codec: wire primitives, decode budget, record batch encoder, compression
<a href="#lib_kapicli"></a>

lib_kapicli holds what a Kafka producer needs to talk to a broker, under license
Apache, so an open tool can link it.  It compiles ns `kafka` (the shared types)
and ns `kapicli` (the client APIs), and lib_kafka links it.

| file                       | holds |
| -------------------------- | ----- |
| include/lib_kapicli.inl.h  | wire primitives: ints, varints, lengths, strings, bytes |
| cpp/lib_kapicli/budget.cpp | the memory budget of the decode of one frame |
| cpp/lib_kapicli/encode.cpp | record batch, record and header encoder, with CRC |
| cpp/lib_kapicli/codec.cpp  | Compress through lib_gzip, and batch attributes |

- The generated codec of `kafka2` and `kapicli` calls the primitives and the budget.
- A response a broker sends is untrusted input, so each decoder spends from the
  budget before it allocates.
- The record batch decoder and every decompressor stay in lib_kafka (license ARND).
  Ns `kapicli` carries a record set as its wire bytes, so its codec calls none of
  them.  A producer writes the field with `EncodeRecordSet` and marks it present
  (`records_SetPresent`); a field not present goes out as a null record set.
