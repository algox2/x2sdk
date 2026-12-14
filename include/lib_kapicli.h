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
// Header: include/lib_kapicli.h
//

#include "include/gen/kafka_gen.h"
#include "include/gen/kafka_gen.inl.h"
#include "include/gen/lib_gzip_gen.h"
#include "include/gen/lib_kapicli_gen.h"
#include "include/gen/lib_kapicli_gen.inl.h"

namespace lib_kapicli { // update-hdr
    // Dear human:
    //     Text from here to the closing curly brace was produced by scanning
    //     source files. Editing this text is futile.
    //     To refresh the contents of this section, run 'update-hdr'.
    //     To convert this section to a hand-written section, remove the word 'update-hdr' from namespace line.

    // -------------------------------------------------------------------
    // cpp/lib_kapicli/budget.cpp
    //

    // Give the decode of a frame of NBYTE bytes its memory budget: 64 MB of inflated records plus
    // 16 bytes per wire byte, which holds a frame of the smallest records (7 wire bytes each, one
    // kafka::Record each), or the room a wider bound leaves (FDb.decode_room, -1 for none) when that
    // is less.  The generated <Header>Msgs_KafkaDecode calls it before each frame, so every decoder
    // of client bytes runs under it.
    void DecodeBudgetReset(i64 nbyte);

    // Spend NBYTE bytes of the frame's decode budget for memory the decode is about to allocate.
    // Return false, spending nothing, when NBYTE is negative or past what is left; the decode then
    // fails, as for any frame that does not decode.  A spend past what is left marks the frame
    // refused for want of room (DecodeWaitQ).
    bool DecodeSpendMaybe(i64 nbyte);

    // Mark the current frame refused for want of room (DecodeWaitQ): a decoder that stopped
    // short of the budget's end, as an inflate cut at what the budget left, calls it.
    void DecodeRefuse();

    // Return the bytes the decode of the current frame has spent of its grant.
    i64 DecodeSpentN();

    // True when the decode of the current frame failed for want of the room a wider bound left
    // (DecodeBudgetReset), not for its own budget or its bytes: the frame may decode once that room
    // grows.
    bool DecodeWaitQ();

    // -------------------------------------------------------------------
    // cpp/lib_kapicli/codec.cpp
    //

    // Return the codec of lib_gzip that kafka compression CODEC names, or NULL for a value
    // the kafka protocol does not define.  The names agree: kafka's lz4 is an LZ4 frame, and
    // its snappy one raw block.
    lib_gzip::FCodec *GzipCodec(kafka::Compression codec);

    // Compress IN, appending the packed bytes to OUT, in the format CODEC names, at the
    // codec's default level.  False for a codec value the kafka protocol does not define; a
    // failure of the codec throws lib_gzip.compress_error (lib_gzip::Compress).
    bool Compress(kafka::Compression codec, algo::memptr in, algo::cstring &out);

    // The compression codec BATCH declares: bits 0-2 of its attributes.
    kafka::Compression BatchCompression(kafka::RecordBatch &batch);

    // True if BATCH is a control batch (attributes bit 5): a marker the broker
    // writes into a partition, never a batch a client may produce.
    bool ControlBatchQ(kafka::RecordBatch &batch);

    // True if BATCH is transactional (attributes bit 4): its records stand only once
    // the producer's transaction commits.
    bool TransactionalQ(kafka::RecordBatch &batch);

    // Set the timestamp type of BATCH, attributes bit 3, to TYPE.  Under
    // log_append_time every record takes the batch's max timestamp; under
    // create_time each keeps its own.
    void BatchTimestampTypeSet(kafka::RecordBatch &batch, kafka::TimestampType type);

    // -------------------------------------------------------------------
    // cpp/lib_kapicli/encode.cpp
    //

    // Append every batch of SET to BUF, one after another, as a partition's records
    // field carries them on the wire.
    void EncodeRecordSet(algo::ByteAry &buf, kafka::RecordSet &set);

    // Append BATCH to BUF in the v2 batch format, with length and CRC filled in and
    // the records compressed by the codec its attributes name.  A batch whose wire holds
    // its count and records as stored writes those bytes behind its own header fields,
    // compressing nothing.
    void EncodeRecordBatch(algo::ByteAry &buf, kafka::RecordBatch &batch);
    void EncodeRecord(algo::ByteAry &buf, kafka::Record &record);
    void EncodeHeader(algo::ByteAry &buf, kafka::Header &header);

    // -------------------------------------------------------------------
    // include/lib_kapicli.inl.h
    //
    inline void EncodeU16(algo::ByteAry &buf, u16 value);
    inline bool DecodeU16(algo::memptr &buf, u16 &result);
    inline void EncodeI16(algo::ByteAry &buf, i16 value);
    inline bool DecodeI16(algo::memptr &buf, i16 &result);
    inline void EncodeU32(algo::ByteAry &buf, u32 value);
    inline bool DecodeU32(algo::memptr &buf, u32 &result);
    inline void EncodeI32(algo::ByteAry &buf, i32 value);
    inline bool DecodeI32(algo::memptr &buf, i32 &result);
    inline void EncodeU64(algo::ByteAry &buf, u64 value);
    inline bool DecodeU64(algo::memptr &buf, u64 &result);
    inline void EncodeI64(algo::ByteAry &buf, i64 value);
    inline bool DecodeI64(algo::memptr &buf, i64 &result);
    inline void EncodeF64(algo::ByteAry &buf, double value);
    inline bool DecodeF64(algo::memptr &buf, double &value);
    inline void EncodeUnsignedVarint(algo::ByteAry &buf, u32 value);
    inline bool DecodeUnsignedVarint(algo::memptr &buf, u32 &result);
    inline void EncodeSignedVarint(algo::ByteAry &buf, i32 value);
    inline bool DecodeSignedVarint(algo::memptr &buf, i32 &result);
    inline void EncodeUnsignedVarlong(algo::ByteAry &buf, u64 value);
    inline bool DecodeUnsignedVarlong(algo::memptr &buf, u64 &result);
    inline void EncodeSignedVarlong(algo::ByteAry &buf, i64 value);
    inline bool DecodeSignedVarlong(algo::memptr &buf, i64 &result);

    // Append to BUF the length VALUE of a string, bytes or array.  With COMPACT the
    // length is an unsigned varint of VALUE+1, and of 0 when NULLABLE and not
    // PRESENT; without it, F writes VALUE as a T, or -1 when NULLABLE and not PRESENT.
    template <typename T, void (*F)(algo::ByteAry&,T)> inline void EncodeLen(algo::ByteAry &buf, u32 value, bool present, bool nullable, bool compact);

    // Read from BUF the length of a string, bytes or array, encoded as EncodeLen
    // writes it with the same NULLABLE and COMPACT, into RESULT and PRESENT.
    // Return false on a short read, or on a negative length that is not NULLABLE.
    template <typename T, bool (*F)(algo::memptr&,T&)> bool DecodeLen(algo::memptr &buf, u32 &result, bool &present, bool nullable, bool compact);
    inline void EncodeArrayLen(algo::ByteAry &buf, i32 value, bool present, bool nullable, bool compact);

    // decode array
    inline bool DecodeArrayLen(algo::memptr &buf, u32 &result, bool &present, bool nullable, bool compact);
    inline void EncodeBytes(algo::ByteAry &buf, algo::memptr value, bool present, bool nullable, bool compact);
    inline bool DecodeBytes(algo::memptr &buf, algo::memptr &result, bool &present, bool nullable, bool compact);

    // Decode a bytes field into RESULT, a copy the decoded request owns, so the copy spends its
    // length of the frame's decode budget (DecodeSpendMaybe) and counts in the gateway's decode room
    // while the request is held.  The memptr form points into the frame and spends nothing.
    inline bool DecodeBytes(algo::memptr &buf, algo::ByteAry &result, bool &present, bool nullable, bool compact);
    inline void EncodeString(algo::ByteAry &buf, strptr value, bool present, bool nullable, bool compact);
    inline bool DecodeString(algo::memptr &buf, strptr &result, bool &present, bool nullable, bool compact);
    template<typename T> inline bool DecodeString(algo::memptr &buf, T &result, bool &present, bool nullable, bool compact);
}
