// Copyright (C) 2025-2026 AlgoX2 Corp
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
// Header: include/lib_kapicli.inl.h
//

#pragma once

inline void lib_kapicli::EncodeU16(algo::ByteAry &buf, u16 value) {
    algo::EncodeBEU16(buf,value);
}

inline bool lib_kapicli::DecodeU16(algo::memptr &buf, u16 &result) {
    return algo::DecodeBEU16(buf,result);
}

//------------------------------------------------------------------------------

inline void lib_kapicli::EncodeI16(algo::ByteAry &buf, i16 value) {
    algo::EncodeBEI16(buf,value);
}

inline bool lib_kapicli::DecodeI16(algo::memptr &buf, i16 &result) {
    return algo::DecodeBEI16(buf,result);
}

//------------------------------------------------------------------------------

inline void lib_kapicli::EncodeU32(algo::ByteAry &buf, u32 value) {
    algo::EncodeBEU32(buf,value);
}

inline bool lib_kapicli::DecodeU32(algo::memptr &buf, u32 &result) {
    return algo::DecodeBEU32(buf,result);
}

//------------------------------------------------------------------------------

inline void lib_kapicli::EncodeI32(algo::ByteAry &buf, i32 value) {
    algo::EncodeBEI32(buf,value);
}

inline bool lib_kapicli::DecodeI32(algo::memptr &buf, i32 &result) {
    return algo::DecodeBEI32(buf,result);
}

//------------------------------------------------------------------------------

inline void lib_kapicli::EncodeU64(algo::ByteAry &buf, u64 value) {
    algo::EncodeBEU64(buf,value);
}

inline bool lib_kapicli::DecodeU64(algo::memptr &buf, u64 &result) {
    return algo::DecodeBEU64(buf,result);
}

//------------------------------------------------------------------------------

inline void lib_kapicli::EncodeI64(algo::ByteAry &buf, i64 value) {
    algo::EncodeBEI64(buf,value);
}

inline bool lib_kapicli::DecodeI64(algo::memptr &buf, i64 &result) {
    return algo::DecodeBEI64(buf,result);
}

// -----------------------------------------------------------------------------

inline void lib_kapicli::EncodeF64(algo::ByteAry &buf, double value) {
    algo::EncodeBEF64(buf,value);
}

inline bool lib_kapicli::DecodeF64(algo::memptr &buf, double &value) {
    return algo::DecodeBEF64(buf,value);
}

// -----------------------------------------------------------------------------

inline void lib_kapicli::EncodeUnsignedVarint(algo::ByteAry &buf, u32 value) {
    algo::EncodeVLCLEU32(buf,value);
}

inline bool lib_kapicli::DecodeUnsignedVarint(algo::memptr &buf, u32 &result) {
    return algo::DecodeVLCLEU32(buf,result);
}

//------------------------------------------------------------------------------

inline void lib_kapicli::EncodeSignedVarint(algo::ByteAry &buf, i32 value) {
    algo::EncodeVLCLEI32Z(buf,value);
}

inline bool lib_kapicli::DecodeSignedVarint(algo::memptr &buf, i32 &result) {
    return algo::DecodeVLCLEI32Z(buf,result);
}

//------------------------------------------------------------------------------

inline void lib_kapicli::EncodeUnsignedVarlong(algo::ByteAry &buf, u64 value) {
    algo::EncodeVLCLEU64(buf,value);
}

inline bool lib_kapicli::DecodeUnsignedVarlong(algo::memptr &buf, u64 &result) {
    return algo::DecodeVLCLEU64(buf,result);
}

//------------------------------------------------------------------------------

inline void lib_kapicli::EncodeSignedVarlong(algo::ByteAry &buf, i64 value) {
    algo::EncodeVLCLEI64Z(buf,value);
}

inline bool lib_kapicli::DecodeSignedVarlong(algo::memptr &buf, i64 &result) {
    return algo::DecodeVLCLEI64Z(buf,result);
}

// -----------------------------------------------------------------------------

// Append to BUF the length VALUE of a string, bytes or array.  With COMPACT the
// length is an unsigned varint of VALUE+1, and of 0 when NULLABLE and not
// PRESENT; without it, F writes VALUE as a T, or -1 when NULLABLE and not PRESENT.
template <typename T, void (*F)(algo::ByteAry&,T)> inline void lib_kapicli::EncodeLen(algo::ByteAry &buf, u32 value, bool present, bool nullable, bool compact) {
    if (compact) {
        lib_kapicli::EncodeUnsignedVarint(buf, i32(nullable && !present ? 0 : value+1));
    } else {
        F(buf, T(nullable && !present ? -1 : value));
    }
}

// Read from BUF the length of a string, bytes or array, encoded as EncodeLen
// writes it with the same NULLABLE and COMPACT, into RESULT and PRESENT.
// Return false on a short read, or on a negative length that is not NULLABLE.
template <typename T, bool (*F)(algo::memptr&,T&)> bool lib_kapicli::DecodeLen(algo::memptr &buf, u32 &result, bool &present, bool nullable, bool compact) {
    bool ok(true);
    if (compact) {
        u32 len(0);
        ok = lib_kapicli::DecodeUnsignedVarint(buf,len);
        if (nullable) {
            present = ok && len > 0;
            result = present ? len-1 : 0;
        } else {
            present = ok;
            result = len > 0 ? len-1 : 0;
        }
    } else {
        T len(0);
        ok = F(buf,len);
        if (nullable) {
            present = ok && len >= 0;
        } else {
            ok = ok && len >= 0;
            present = ok;
        }
        result = ok && present ? len : 0;
    }
    return ok;
}

// -----------------------------------------------------------------------------

inline void lib_kapicli::EncodeArrayLen(algo::ByteAry &buf, i32 value, bool present, bool nullable, bool compact) {
    EncodeLen<i32,lib_kapicli::EncodeI32>(buf,value,present,nullable,compact);
}

// decode array
inline bool lib_kapicli::DecodeArrayLen(algo::memptr &buf, u32 &result, bool &present, bool nullable, bool compact) {
    return DecodeLen<i32,DecodeI32>(buf,result,present,nullable,compact);
}

// -----------------------------------------------------------------------------

inline void lib_kapicli::EncodeBytes(algo::ByteAry &buf, algo::memptr value, bool present, bool nullable, bool compact) {
    EncodeLen<i32,EncodeI32>(buf,elems_N(value),present,nullable,compact);
    if (!nullable || present) {
        ary_Addary(buf,value);
    }
}

inline bool lib_kapicli::DecodeBytes(algo::memptr &buf, algo::memptr &result, bool &present, bool nullable, bool compact) {
    result = algo::memptr();
    u32 len(0);
    return DecodeLen<i32,DecodeI32>(buf,len,present,nullable,compact)
        && algo::DecodeNBytes(buf,len,result);
}

// Decode a bytes field into RESULT, a copy the decoded request owns, so the copy spends its
// length of the frame's decode budget (DecodeSpendMaybe) and counts in the gateway's decode room
// while the request is held.  The memptr form points into the frame and spends nothing.
inline bool lib_kapicli::DecodeBytes(algo::memptr &buf, algo::ByteAry &result, bool &present, bool nullable, bool compact) {
    algo::memptr tmp;
    bool ok = DecodeBytes(buf,tmp,present,nullable,compact) && DecodeSpendMaybe(elems_N(tmp));
    ary_Setary(result,ok ? tmp : algo::memptr());
    return ok;
}

// -----------------------------------------------------------------------------

inline void lib_kapicli::EncodeString(algo::ByteAry &buf, strptr value, bool present, bool nullable, bool compact) {
    EncodeLen<i16,EncodeI16>(buf,elems_N(value),present,nullable,compact);
    if (!nullable || present) {
        ary_Addary(buf,strptr_ToMemptr(value));
    }
}

inline bool lib_kapicli::DecodeString(algo::memptr &buf, strptr &result, bool &present, bool nullable, bool compact) {
    result = strptr();
    u32 len(0);
    return DecodeLen<i16,DecodeI16>(buf,len,present,nullable,compact)
        && algo::DecodeNChars(buf,len,result);
}

template<typename T> inline bool lib_kapicli::DecodeString(algo::memptr &buf, T &result, bool &present, bool nullable, bool compact) {
    algo::strptr tmp;
    bool ok = DecodeString(buf,tmp,present,nullable,compact);
    result = tmp;
    return ok;
}
