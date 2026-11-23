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
// Target: lib_rocksdb (lib) -- Keyed state in a local RocksDB, written into a userproc's checkpoints
// Exceptions: yes
// Header: include/lib_rocksdb.inl.h
//
// The parts of the map cursor that only read the cursor.

#pragma once

// True while CURS stands on an entry of the map.
inline bool lib_rocksdb::Map_curs_ValidQ(lib_rocksdb::Map_curs &curs) {
    return curs.E.valid;
}

// Return the entry under CURS.  Its map key and value stay valid until the
// cursor moves.
inline lib_rocksdb::Mapentry &lib_rocksdb::Map_curs_Access(lib_rocksdb::Map_curs &curs) {
    return curs.E;
}
