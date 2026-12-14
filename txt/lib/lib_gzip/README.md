## lib_gzip - Compress and inflate bytes in each codec of serdedb.codec: gzip, Zstandard, LZ4, Snappy
<a href="#lib_gzip"></a>
lib_gzip compresses and inflates bytes in each codec of `serdedb.codec`, one wire
form of compressed bytes each.  lib_parquet, lib_kafka, lib_kapicli, x2s3, x2s3read
and the OTLP tools call it.

```inline-command: acr serdedb.codec
```

- `Compress` appends the compressed bytes to its output, at a level or the codec's
  default.
- `Inflate` appends the inflated bytes to its output.  The bytes must end where the
  codec's data ends, and a nonzero `max_out` bounds how far the output grows: an output
  past it fails as capped.  A failure leaves the output as it was.
- A framing that one protocol adds stays with that protocol's library: Kafka's xerial
  Snappy in lib_kafka, the exact page size in lib_parquet.
- `Gzip` and `Gunzip` are the gzip codec on a whole buffer.  `GzipBegin`, `GzipWrite`
  and `GzipEnd` compress a stream that arrives in pieces into one gzip file, as x2s3
  writes an object.
