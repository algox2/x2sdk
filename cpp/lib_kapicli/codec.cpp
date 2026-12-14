// Copyright (C) 2026 AlgoX2 Corp
//
// License: Apache
// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except in compliance with the License.
// You may obtain a copy of the License at
//
//     http://www.apache.org/licenses/LICENSE-2.0
//
// Unless required by applicable law or agreed to in writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.
//
// Target: lib_kapicli (lib) -- Kafka client codec: wire primitives, decode budget, record batch encoder, compression
// Exceptions: yes
// Source: cpp/lib_kapicli/codec.cpp
//
// Compress the records payload of a kafka record batch a client produces, through the
// codec of lib_gzip that the batch's compression names (GzipCodec), and read and set the
// attributes of a batch.  The decompressors live in lib_kafka.

#include "include/algo.h"
#include "include/lib_kapicli.h"
#include "include/lib_kapicli.inl.h"
#include "include/lib_gzip.h"

// Return the codec of lib_gzip that kafka compression CODEC names, or NULL for a value
// the kafka protocol does not define.  The names agree: kafka's lz4 is an LZ4 frame, and
// its snappy one raw block.
lib_gzip::FCodec *lib_kapicli::GzipCodec(kafka::Compression codec) {
    const char *name = kafka::value_ToCstr(codec);
    return name ? lib_gzip::ind_codec_Find(algo::strptr(name)) : NULL;
}

// Compress IN, appending the packed bytes to OUT, in the format CODEC names, at the
// codec's default level.  False for a codec value the kafka protocol does not define; a
// failure of the codec throws lib_gzip.compress_error (lib_gzip::Compress).
bool lib_kapicli::Compress(kafka::Compression codec, algo::memptr in, algo::cstring &out) {
    lib_gzip::FCodec *row = GzipCodec(codec);
    if (row) {
        lib_gzip::Compress(*row, in, 0, out);
    }
    return row != NULL;
}

// The compression codec BATCH declares: bits 0-2 of its attributes.
kafka::Compression lib_kapicli::BatchCompression(kafka::RecordBatch &batch) {
    return kafka::Compression(batch.attributes & 0b111);
}

// True if BATCH is a control batch (attributes bit 5): a marker the broker
// writes into a partition, never a batch a client may produce.
bool lib_kapicli::ControlBatchQ(kafka::RecordBatch &batch) {
    return (batch.attributes & 0x20) != 0;
}

// True if BATCH is transactional (attributes bit 4): its records stand only once
// the producer's transaction commits.
bool lib_kapicli::TransactionalQ(kafka::RecordBatch &batch) {
    return (batch.attributes & 0x10) != 0;
}

// Set the timestamp type of BATCH, attributes bit 3, to TYPE.  Under
// log_append_time every record takes the batch's max timestamp; under
// create_time each keeps its own.
void lib_kapicli::BatchTimestampTypeSet(kafka::RecordBatch &batch, kafka::TimestampType type) {
    bool logappend = type.value == kafka_TimestampType_log_append_time;
    batch.attributes = i16((batch.attributes & ~0x08) | (logappend ? 0x08 : 0));
}
