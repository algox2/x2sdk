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
// Header: include/lib_rocksdb.h
//

#pragma once
#include "include/gen/lib_rocksdb_gen.h"
#include "include/gen/lib_rocksdb_gen.inl.h"
#include "include/lib_ams.h"

namespace lib_rocksdb {
    // Cursor over the entries of one key of a map table, in byte order of the
    // map key, up from the smallest map key or down from the largest:
    // ind_beg(lib_rocksdb::Map_curs, entry, table, key, lib_rocksdb_Dir_down, lower, limit) {
    //     use entry.mapkey and entry.val
    // }ind_end;
    struct Map_curs {
        typedef lib_rocksdb::Mapentry ChildType;
        lib_rocksdb::Mapentry E;
    };
}

namespace lib_rocksdb { // update-hdr
    // Dear human:
    //     Text from here to the closing curly brace was produced by scanning
    //     source files. Editing this text is futile.
    //     To refresh the contents of this section, run 'update-hdr'.
    //     To convert this section to a hand-written section, remove the word 'update-hdr' from namespace line.

    // -------------------------------------------------------------------
    // cpp/lib_rocksdb/lib_rocksdb.cpp
    //

    // Open the store in DIR's live subdirectory with a block cache of CACHE_MB megabytes and
    // RocksDB's default memtable, keeping the rows the last run wrote, and bind every declared
    // table.  The memtable stays at the default because the ctxledger store read 15-35% slower
    // at p50 with the 16 MB one that CkptOpen sets.  DIR stays locked until Close.  A DIR another process holds, a store already
    // open, a declared table whose stored kind differs, or a RocksDB error ends the process.
    void Open(algo::strptr dir, u32 cache_mb);

    // Close the store, free its options and column family handles, and release the lock on
    // the state directory, whose lock file goes with it.  RocksDB writes the rows still only
    // in memory to disk as it closes, so the next Open finds every row written before the
    // Close.  With dispose set, Close deletes the store: it removes the live, snap and
    // restore subdirectories while it holds the lock, then the state directory when nothing
    // else is left in it.  The table declaration stays, so the next Open serves the same
    // tables.  The open upload and restore files close.  A store that is not open is left
    // alone.
    void Close();

    // Close the store as the process exits, so a store the app left open writes its rows to
    // disk, or is deleted when dispose is set, and releases its directory lock.  The generated
    // uninit of lib_rocksdb's FDb calls this after the app's Main returns.
    //     (user-implemented function, prototype is in amc-generated header)
    // void c_rdb_Cleanup(); // dmmeta.ffunc:lib_rocksdb.FDb.c_rdb.Cleanup

    // Declare a table named NAME whose rows are of KIND, and return it.  The table's rows
    // live in the column family named NAME, and the app may declare it before or after Open.
    // On an open store the call finds or creates the column family.  When the store holds the
    // table already, its stored kind must equal KIND, or the process ends; a new table
    // records it.  The returned row never moves, so the app may keep a reference to it.  An
    // empty name, the name default, which holds the metadata, or a name declared twice ends
    // the process.
    lib_rocksdb::FTable &TableAdd(algo::strptr name, lib_rocksdb::Kind kind);

    // Step: release the input that WriteEnd held, once the store is no longer near
    // RocksDB's write stop.  The step runs every 10 ms while the hold stands, and
    // never otherwise.  RocksDB reports a finished flush only to a C++
    // EventListener, which the C API this library uses cannot install, so the step
    // asks RocksDB instead.  Each pass reads a few counters RocksDB keeps in
    // memory.
    //
    // Take a flush that fails during the hold, on a full disk under the state
    // directory.  The memtables that wait for it never flush, so the pressure never
    // ends, and the reader would hold its input for good while its heartbeats tell
    // the supervisor it is healthy.  A write would have met RocksDB's background
    // error and ended the process with the error named.  So the step ends the
    // process the same way once RocksDB counts a background error after the hold
    // began.  The count covers the store's whole life, so an error RocksDB counted
    // and recovered from before the hold, with writes going on, does not end it.
    //     (user-implemented function, prototype is in amc-generated header)
    // void input_hold_Step(); // dmmeta.fstep:lib_rocksdb.FDb.input_hold

    // Set VAL to the value of KEY in the value table TABLE and return true.  When KEY has no
    // value, VAL is emptied and the return is false.
    bool Get(lib_rocksdb::FTable &table, algo::strptr key, algo::ByteAry &val);

    // Set the value of KEY in the value table TABLE to VAL, replacing any value it had.
    void Put(lib_rocksdb::FTable &table, algo::strptr key, algo::memptr val);

    // Delete KEY from TABLE, which may be of any kind: the value of a value table, or every
    // entry of a map table.  A map loses its entries in one range delete, so the call costs
    // the same for any number of entries.  A key with nothing stored is left as it is.
    void Del(lib_rocksdb::FTable &table, algo::strptr key);

    // Set VAL to the value of the entry MAPKEY of KEY in the map table TABLE and return true.
    // When the entry does not exist, VAL is emptied and the return is false.
    bool MapGet(lib_rocksdb::FTable &table, algo::strptr key, algo::strptr mapkey, algo::ByteAry &val);

    // Set the value of the entry MAPKEY of KEY in the map table TABLE to VAL, replacing any
    // value it had.  A map key is any bytes, and the entries of a key sort in byte order of
    // their map keys.
    void MapPut(lib_rocksdb::FTable &table, algo::strptr key, algo::strptr mapkey, algo::memptr val);

    // Delete the entry MAPKEY of KEY in the map table TABLE.  An entry that does not exist is
    // left as it is.
    void MapDel(lib_rocksdb::FTable &table, algo::strptr key, algo::strptr mapkey);

    // Return VAL as a map key of eight big-endian bytes.  Such map keys sort as their numbers
    // do, so a stream position makes a map key that the map cursor walks in position order.
    tempstr EncodeMapkeyU64(u64 val);

    // Destroy the iterator of ENTRY, then the read options that hold its bounds.  The
    // generated uninit of Mapentry calls this, so a map cursor frees both as it goes out of
    // scope.  The bound bytes, fields of ENTRY too, are freed after it, so they outlive the
    // iterator.
    //     (user-implemented function, prototype is in amc-generated header)
    // void c_iter_Cleanup(lib_rocksdb::Mapentry &entry); // dmmeta.ffunc:lib_rocksdb.Mapentry.c_iter.Cleanup

    // Open CURS over the entries of KEY in the map table TABLE, and stand it on the first
    // entry.  DIR is up or down: up starts at the smallest map key, down at the largest.  CURS
    // reads no entry whose map key is below LOWER.  It hands out at most LIMIT entries, 0 for
    // no limit, so down with LIMIT N reads the N largest map keys.  The cursor sees the map as
    // it was at the Reset, so the app may write to the map during the walk.
    //
    // The iterator gets RocksDB bounds: the RocksDB key of LOWER below, and the first RocksDB
    // key past KEY's entries above.  A Del or MapDel leaves a tombstone that an iterator steps
    // over, so with LOWER at the oldest live map key a walk down stops at it and meets no
    // tombstone of the entries deleted below it.  A LIMIT stops a walk at its last entry
    // without a step past it.
    void Map_curs_Reset(lib_rocksdb::Map_curs &curs, lib_rocksdb::FTable &table, algo::strptr key, lib_rocksdb::Dir dir, algo::strptr lower = "", u32 limit = 0);

    // Step CURS to the next entry in its direction: the next larger map key up, or the next
    // smaller one down.  Once CURS has handed out its limit, the iterator stays where it is.
    void Map_curs_Next(lib_rocksdb::Map_curs &curs);

    // Open the store empty and put it into the app's checkpoints: snapshots write it and a
    // resume restores it before the first input.  Call once after CkptInit, before
    // BeginConnect.  DIR is the state directory; empty picks temp/rocksdb/<state stream path
    // without its leading />, so the stream path nests as directories.  CACHE_MB 0 means 64.
    // The memtable is 16 MB, a quarter of RocksDB's default, since a take flushes it.  The
    // process exit deletes the store.
    //
    // The call also makes the state stream the process's own: lib_x2cli opens it held, so the
    // gateway refuses a second process, a twin included, that names it.  A RocksDB snapshot's
    // bytes differ from one process to the next, so two writers at one stream's positions
    // would leave a run of both.  The directory named after the stream is then one process's
    // too.
    void CkptOpen(algo::strptr dir = "", u32 cache_mb = 0);

    // -------------------------------------------------------------------
    // include/lib_rocksdb.inl.h
    //

    // True while CURS stands on an entry of the map.
    inline bool Map_curs_ValidQ(lib_rocksdb::Map_curs &curs);

    // Return the entry under CURS.  Its map key and value stay valid until the
    // cursor moves.
    inline lib_rocksdb::Mapentry &Map_curs_Access(lib_rocksdb::Map_curs &curs);
}

#include "include/lib_rocksdb.inl.h"
