## lib_thrift - Thrift compact protocol primitives for amc's thrift codec
<a href="#lib_thrift"></a>

`lib_thrift` reads and writes the values of the Thrift compact protocol: field headers,
list headers, the scalar types, and a skip of a value of any compact type.  The codec that
amc generates for a `dmmeta.cthrift` struct calls it
([Thrift compact codec](/txt/exe/amc/thrift.md)).  Integers and lengths go through the
varints of `algo`, and a skip of a nested value takes the nesting bound that `algo_lib` keeps for every
generated wire codec.
