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
// Target: lib_pb (lib) -- Protocol buffer wire format: decode submessages, strings and bytes
// Exceptions: yes
// Source: cpp/lib_pb/lib_pb.cpp
//

#include "include/algo.h"
#include "include/lib_pb.h"
#include "include/lib_pb.inl.h"

// Decode length-delimited bytes from buf into result, which points into buf's
// memory (zero-copy)
bool lib_pb::DecodeSubmsg(algo::memptr &buf, algo::memptr &result) {
    u32 len(0);
    bool ok = algo::DecodeVLCLEU32(buf, len);
    ok = ok && algo::DecodeNBytes(buf, len, result);
    return ok;
}

// Decode length-delimited string
bool lib_pb::DecodeString(algo::memptr &buf, algo::cstring &result) {
    algo::memptr bytes;
    bool ok = lib_pb::DecodeSubmsg(buf, bytes);
    if (ok) {
        result = strptr((char*)bytes.elems, bytes.n_elems);
    }
    return ok;
}

// Decode length-delimited bytes into a ByteAry.  The decoded value replaces what
// RESULT held, as DecodeString does with a cstring: the generated codec decodes
// a singular field in place, so a repeated field number must leave the later
// value alone and a reused record must not accumulate payloads.
bool lib_pb::DecodeBytes(algo::memptr &buf, algo::ByteAry &result) {
    algo::memptr bytes;
    bool ok = lib_pb::DecodeSubmsg(buf, bytes);
    if (ok) {
        ary_Setary(result, bytes);
    }
    return ok;
}

// Skip an unknown field based on its wire type
// wire_type 0: varint
// wire_type 1: 64-bit fixed
// wire_type 2: length-delimited
// wire_type 5: 32-bit fixed
bool lib_pb::SkipField(algo::memptr &buf, u8 wire_type) {
    bool ok = false;
    if (wire_type == 0) {
        // Varint: read and discard
        u64 tmp(0);
        ok = algo::DecodeVLCLEU64(buf, tmp);
    } else if (wire_type == 1) {
        // 64-bit: skip 8 bytes
        ok = elems_N(buf) >= 8;
        if (ok) {
            buf = RestFrom(buf, 8);
        }
    } else if (wire_type == 2) {
        // Length-delimited: read length, skip that many bytes
        algo::memptr tmp;
        ok = lib_pb::DecodeSubmsg(buf, tmp);
    } else if (wire_type == 5) {
        // 32-bit: skip 4 bytes
        ok = elems_N(buf) >= 4;
        if (ok) {
            buf = RestFrom(buf, 4);
        }
    }
    return ok;
}
