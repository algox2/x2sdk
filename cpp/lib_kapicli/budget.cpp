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
// Source: cpp/lib_kapicli/budget.cpp
//
// The memory budget of the decode of one frame.  A peer's bytes are untrusted input, so each
// decoder spends from this budget before it allocates.

#include "include/algo.h"
#include "include/lib_kapicli.h"
#include "include/lib_kapicli.inl.h"

// Give the decode of a frame of NBYTE bytes its memory budget: 64 MB of inflated records plus
// 16 bytes per wire byte, which holds a frame of the smallest records (7 wire bytes each, one
// kafka::Record each), or the room a wider bound leaves (FDb.decode_room, -1 for none) when that
// is less.  The generated <Header>Msgs_KafkaDecode calls it before each frame, so every decoder
// of client bytes runs under it.
void lib_kapicli::DecodeBudgetReset(i64 nbyte) {
    i64 own = (i64(64) << 20) + 16 * i64_Max(nbyte, 0);
    _db.decode_capped = _db.decode_room >= 0 && _db.decode_room < own;
    _db.decode_left = _db.decode_capped ? _db.decode_room : own;
    _db.decode_grant = _db.decode_left;
    _db.decode_refused = false;
}

// Spend NBYTE bytes of the frame's decode budget for memory the decode is about to allocate.
// Return false, spending nothing, when NBYTE is negative or past what is left; the decode then
// fails, as for any frame that does not decode.  A spend past what is left marks the frame
// refused for want of room (DecodeWaitQ).
bool lib_kapicli::DecodeSpendMaybe(i64 nbyte) {
    bool ok = nbyte >= 0 && nbyte <= _db.decode_left;
    if (ok) {
        _db.decode_left -= nbyte;
    } else if (nbyte > _db.decode_left) {
        _db.decode_refused = true;
    }
    return ok;
}

// Mark the current frame refused for want of room (DecodeWaitQ): a decoder that stopped
// short of the budget's end, as an inflate cut at what the budget left, calls it.
void lib_kapicli::DecodeRefuse() {
    _db.decode_refused = true;
}

// Return the bytes the decode of the current frame has spent of its grant.
i64 lib_kapicli::DecodeSpentN() {
    return _db.decode_grant - _db.decode_left;
}

// True when the decode of the current frame failed for want of the room a wider bound left
// (DecodeBudgetReset), not for its own budget or its bytes: the frame may decode once that room
// grows.
bool lib_kapicli::DecodeWaitQ() {
    return _db.decode_capped && _db.decode_refused;
}
