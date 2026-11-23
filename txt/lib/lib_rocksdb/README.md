## lib_rocksdb - Keyed state in a local RocksDB, written into a userproc's checkpoints
<a href="#lib_rocksdb"></a>
A native userproc keeps its keyed state in tables of a local RocksDB through
this library, and the library writes the store into the process's checkpoints.
[rocksdb-state.md](/txt/x2/rocksdb-state.md) is the user's guide, and
[lib_rocksdb.md](/txt/rule/lib_rocksdb.md) states the rules.
