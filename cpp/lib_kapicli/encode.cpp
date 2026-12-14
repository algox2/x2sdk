// Copyright (C) 2024-2026 AlgoX2 Corp
// Copyright (C) 2024 AlgoRND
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
// Source: cpp/lib_kapicli/encode.cpp
//
// Encode the kafka record batch, its records and their headers, the inverse of the
// decoder in cpp/lib_kafka/decode.cpp.  A batch whose attributes name a codec gets its
// records compressed, so a test or kapi can exercise a decoder; x2gw answers a fetch
// uncompressed.

#include "include/algo.h"
#include "include/lib_kapicli.h"
#include "include/lib_kapicli.inl.h"

// Append every batch of SET to BUF, one after another, as a partition's records
// field carries them on the wire.
void lib_kapicli::EncodeRecordSet(algo::ByteAry &buf, kafka::RecordSet &set) {
    ind_beg(kafka::RecordSet_batch_curs, batch, set) {
        EncodeRecordBatch(buf, batch);
    }ind_end;
}

// Append BATCH to BUF in the v2 batch format, with length and CRC filled in and
// the records compressed by the codec its attributes name.  A batch whose wire holds
// its count and records as stored writes those bytes behind its own header fields,
// compressing nothing.
void lib_kapicli::EncodeRecordBatch(algo::ByteAry &buf, kafka::RecordBatch &batch) {
    EncodeI64(buf,batch.base_offset);
    int pos_len = ary_N(buf);
    EncodeI32(buf,0); // reserve for batch length
    int pos_len_start = ary_N(buf);
    EncodeI32(buf,batch.partition_leader_epoch);
    algo:: EncodeI8(buf,batch.magic);
    int pos_crc = ary_N(buf);
    EncodeU32(buf,0); // reserve for crc
    int pos_crc_start = ary_N(buf);
    EncodeI16(buf,batch.attributes);
    EncodeI32(buf,batch.last_offset_delta);
    EncodeI64(buf,batch.base_timestamp);
    EncodeI64(buf,batch.max_timestamp);
    EncodeI64(buf,batch.producer_id);
    EncodeI16(buf,batch.producer_epoch);
    EncodeI32(buf,batch.base_sequence);
    // A nonzero codec packs the records as one compressed blob, which
    // DecodeRecordBatch inflates.
    if (ch_N(batch.wire) > 0) {
        ary_Addary(buf,strptr_ToMemptr(batch.wire));
    } else if (BatchCompression(batch) == kafka_Compression_none) {
        EncodeI32(buf,records_N(batch));
        ind_beg(kafka::RecordBatch_records_curs,record,batch) {
            EncodeRecord(buf,record);
        }ind_end;
    } else {
        EncodeI32(buf,records_N(batch));
        algo::ByteAry plain;
        ind_beg(kafka::RecordBatch_records_curs,record,batch) {
            EncodeRecord(plain,record);
        }ind_end;
        algo::cstring packed;
        vrfy(Compress(BatchCompression(batch),ary_Getary(plain),packed), tempstr() << "lib_kapicli.compress_unsupported" << Keyval("codec",BatchCompression(batch)));
        ary_Addary(buf,strptr_ToMemptr(packed));
    }
    // compute and update length
    *(i32*)(buf.ary_elems + pos_len) = htobe32(ary_N(buf) - pos_len_start);
    // compute and update crc
    u32 crc = 0xFFFFFFFF;
    crc = algo::CRC32Step(crc, buf.ary_elems + pos_crc_start, ary_N(buf) - pos_crc_start);
    *(i32*)(buf.ary_elems + pos_crc) = htobe32(~crc);
}

void lib_kapicli::EncodeRecord(algo::ByteAry &buf, kafka::Record &record) {
    int pos = ary_N(buf);
    algo::EncodeU8(buf,record.attributes);
    EncodeSignedVarlong(buf,record.timestamp_delta);
    EncodeSignedVarint(buf,record.offset_delta);
    if (key_PresentQ(record)) {
        EncodeSignedVarint(buf, ch_N(record.key));
        ary_Addary(buf,strptr_ToMemptr(record.key));
    } else {
        EncodeSignedVarint(buf,-1);
    }
    if (value_PresentQ(record)) {
        EncodeSignedVarint(buf,ch_N(record.value));
        ary_Addary(buf,strptr_ToMemptr(record.value));
    } else {
        EncodeSignedVarint(buf,-1);
    }
    EncodeSignedVarint(buf,headers_N(record));
    ind_beg(kafka::Record_headers_curs,header,record) {
        EncodeHeader(buf,header);
    }ind_end;
    algo::ByteAry tmp;
    // compute and insert length
    EncodeSignedVarint(tmp,ary_N(buf)-pos);
    memcpy(ary_AllocNAt(buf,ary_N(tmp),pos).elems,tmp.ary_elems,tmp.ary_n);
}

void lib_kapicli::EncodeHeader(algo::ByteAry &buf, kafka::Header &header) {
    EncodeSignedVarint(buf,ch_N(header.key));
    ary_Addary(buf,strptr_ToMemptr(header.key));
    EncodeSignedVarint(buf,ch_N(header.value));
    ary_Addary(buf,strptr_ToMemptr(header.value));
}
