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
// Source: cpp/lib_rocksdb/lib_rocksdb.cpp
//
// The store: Open and Close, the table declaration, the calls that read and write a
// table's rows by kind (value, map), the map cursor, and the snapshot that CkptOpen puts
// into the app's checkpoints.  The library is this one file, and every function except the
// app's calls is static, because update-hdr declares each non-static function of the target
// in include/lib_rocksdb.h.  A test reaches the snapshot writer and reader through the hooks
// h_ckpt_snap and h_ckpt_state that CkptOpen sets.  The state directory holds the lock file
// and the subdirectories live (the open store), snap (the copy while it is published) and
// restore (the files while they arrive); the store touches nothing else there.  The rules
// are dev.llrule rows (llrule lib_rocksdb); txt/rule/lib_rocksdb.md holds the design.

#include "include/algo.h"
#include "include/lib_rocksdb.h"
#include "include/lib_x2cli.h"
#include <fcntl.h>

// End the process when ERR, set by the RocksDB call that TAG names, holds an error, and
// free the error text RocksDB allocated.
static void RdbCheck(char *err, algo::strptr tag) {
    if (err) {
        tempstr text;
        text << err;
        rocksdb_free(err);
        vrfy(false, tempstr() << tag << Keyval("err", text));
    }
}

// End the process when TABLE is not of kind WANT, which the call that FUNC names requires.
static void KindCheck(lib_rocksdb::FTable &table, lib_rocksdb_KindEnum want, algo::strptr func) {
    lib_rocksdb::Kind kind_want(want);
    vrfy(table.kind == want, tempstr() << "lib_rocksdb.bad_kind"
         << Keyval("table", table.name)
         << Keyval("kind", algo::strptr(lib_rocksdb::value_ToCstr(table.kind)))
         << Keyval("call", func)
         << Keyval("want", algo::strptr(lib_rocksdb::value_ToCstr(kind_want))));
}

// True when a RocksDB key ends the range of KEY's map entries.  The range is every
// RocksDB key that starts with the length byte and KEY, and its end is that prefix with
// its last byte below 0xFF raised by one and the bytes after it dropped.  Only a key of
// 255 bytes that are all 0xFF lacks such a byte.
static bool KeyEndQ(algo::strptr key) {
    bool ret = key.n_elems < 255;
    for (i32 i = 0; i < key.n_elems; i++) {
        ret = ret || u8(key.elems[i]) != 0xFF;
    }
    return ret;
}

// Set OUT to the first RocksDB key past every entry of KEY in a map table: the length
// byte and KEY, with the last byte below 0xFF raised by one and the bytes after it
// dropped.  KEY has such a byte (KeyEndQ).
static void KeyEndSet(algo::ByteAry &out, algo::strptr key) {
    ary_RemoveAll(out);
    ary_Alloc(out) = u8(key.n_elems);
    ary_Addary(out, strptr_ToMemptr(key));
    while (ary_N(out) > 0 && ary_qLast(out) == 0xFF) {
        ary_RemoveLast(out);
    }
    ary_qLast(out)++;
}

// Set rkey to the RocksDB key of KEY in the column family of TABLE: the key length byte,
// the key bytes, and in a map table MAPKEY.  A value table passes an empty MAPKEY.  A key
// longer than 255 bytes ends the process, as does a map table's key of 255 bytes that
// are all 0xFF, whose entries no RocksDB key bounds from above (KeyEndQ).
static void RkeySet(lib_rocksdb::FTable &table, algo::strptr key, algo::strptr mapkey) {
    algo::ByteAry &rkey = lib_rocksdb::_db.rkey;
    vrfy(key.n_elems <= 255, tempstr() << "lib_rocksdb.key_too_long"
         << Keyval("table", table.name)
         << Keyval("len", key.n_elems)
         << Keyval("comment", "a key is at most 255 bytes"));
    vrfy(table.kind != lib_rocksdb_Kind_map || KeyEndQ(key), tempstr() << "lib_rocksdb.key_no_end"
         << Keyval("table", table.name)
         << Keyval("comment", "a map table refuses the key of 255 bytes that are all 0xFF"));
    ary_RemoveAll(rkey);
    ary_Alloc(rkey) = u8(key.n_elems);
    ary_Addary(rkey, strptr_ToMemptr(key));
    ary_Addary(rkey, strptr_ToMemptr(mapkey));
}

// Return RocksDB's handle of the column family that holds the rows of TABLE.  A table
// has none while the store is closed, and the call then ends the process.
static rocksdb_column_family_handle_t *GetHandle(lib_rocksdb::FTable &table) {
    vrfy(table.c_colfam, tempstr() << "lib_rocksdb.closed" << Keyval("table", table.name)
         << Keyval("comment", "a table is read and written while the store is open"));
    return table.c_colfam->c_handle;
}

// Add a row for the column family NAME of the open store, whose RocksDB handle is HANDLE,
// and return it.
static lib_rocksdb::FColfam &ColfamAdd(algo::strptr name, rocksdb_column_family_handle_t *handle) {
    lib_rocksdb::FColfam &colfam = lib_rocksdb::colfam_Alloc();
    colfam.name = name;
    colfam.c_handle = handle;
    (void)lib_rocksdb::colfam_XrefMaybe(colfam);
    return colfam;
}

// Point TABLE at the column family named by its name, which is created when the open
// store has none, and check the table's metadata.  The default column family holds the
// metadata under the table's name: the kind, one byte.  A table with no metadata gets the
// declaration's kind.  Metadata of another size, or a kind that differs from the
// declaration, ends the process, because the stored rows were written for the other kind.
static void TableBind(lib_rocksdb::FTable &table) {
    lib_rocksdb::FDb &db = lib_rocksdb::_db;
    lib_rocksdb::FColfam *colfam = lib_rocksdb::ind_colfam_Find(table.name);
    char *err = NULL;
    if (!colfam) {
        rocksdb_column_family_handle_t *handle = rocksdb_create_column_family(db.c_rdb, db.c_opt, Zeroterm(table.name), &err);
        RdbCheck(err, "lib_rocksdb.create_colfam");
        colfam = &ColfamAdd(table.name, handle);
    }
    table.c_colfam = colfam;
    size_t vlen = 0;
    char *v = rocksdb_get(db.c_rdb, db.c_ropt, table.name.ch_elems, ch_N(table.name), &vlen, &err);
    RdbCheck(err, "lib_rocksdb.get_meta");
    bool found = v != NULL;
    bool sized = vlen == sizeof(lib_rocksdb::Kind);
    lib_rocksdb::Kind have = table.kind;
    if (found && sized) {
        memcpy(&have, v, sizeof(have));
    }
    rocksdb_free(v);
    vrfy(!found || sized, tempstr() << "lib_rocksdb.bad_meta"
         << Keyval("table", table.name)
         << Keyval("len", u64(vlen))
         << Keyval("want", u64(sizeof(lib_rocksdb::Kind)))
         << Keyval("comment", "the store holds metadata of another size for this table"));
    if (!found) {
        rocksdb_put(db.c_rdb, db.c_wopt, table.name.ch_elems, ch_N(table.name), (const char*)&table.kind, sizeof(table.kind), &err);
        RdbCheck(err, "lib_rocksdb.put_meta");
    }
    vrfy(have == table.kind, tempstr() << "lib_rocksdb.table_mismatch"
         << Keyval("table", table.name)
         << Keyval("stored_kind", algo::strptr(lib_rocksdb::value_ToCstr(have)))
         << Keyval("app_kind", algo::strptr(lib_rocksdb::value_ToCstr(table.kind)))
         << Keyval("comment", "the store holds this table with another kind; a changed value layout takes a new table name"));
}

// Open RocksDB in the live subdirectory of the state directory, with the block cache and
// memtable the store was given, and bind every declared table.  The caller holds the
// directory lock.  An error from RocksDB, or a declared table whose metadata differs,
// ends the process.
//
// Writes skip the WAL, and atomic flush writes every column family to disk at once, so
// after a crash the store on disk holds a prefix of the write order across all tables.
// An app that keeps its directory may then store a position after the rows it covers,
// with no write batch.  RocksDB starts its threads with every signal blocked, so the
// handler lib_ams installs for SIGTERM and SIGINT runs on the main thread alone.
static void RdbOpen() {
    lib_rocksdb::FDb &db = lib_rocksdb::_db;
    tempstr live(algo::DirFileJoin(db.dir, "live"));
    algo::CreateDirRecurse(live);
    sigset_t sigall;
    sigset_t sigold;
    sigfillset(&sigall);
    // RocksDB's threads inherit this full mask, so a signal sent to the process reaches the
    // main thread, the one its handler expects to interrupt.
    pthread_sigmask(SIG_SETMASK, &sigall, &sigold);
    rocksdb_options_t *opt = rocksdb_options_create();
    rocksdb_options_set_create_if_missing(opt, 1);
    rocksdb_options_set_atomic_flush(opt, 1);
    rocksdb_options_increase_parallelism(opt, 4);
    rocksdb_options_set_compression(opt, rocksdb_lz4_compression);
    if (db.memtable_mb > 0) {
        rocksdb_options_set_write_buffer_size(opt, size_t(db.memtable_mb) << 20);
    }
    // A column family delays writes at three memtables that wait for their
    // flush and stops them at four.  Input is held at two (WriteEnd), so one
    // input's writes fit between the hold and the delay.
    rocksdb_options_set_max_write_buffer_number(opt, 4);
    if (db.rate_mb > 0) {
        rocksdb_ratelimiter_t *ratelimiter = rocksdb_ratelimiter_create(i64(db.rate_mb) << 20, 100000, 10);
        rocksdb_options_set_ratelimiter(opt, ratelimiter);
        rocksdb_ratelimiter_destroy(ratelimiter);
    }
    rocksdb_block_based_table_options_t *table_opt = rocksdb_block_based_options_create();
    rocksdb_cache_t *cache = rocksdb_cache_create_lru(size_t(db.cache_mb) << 20);
    rocksdb_block_based_options_set_block_cache(table_opt, cache);
    rocksdb_block_based_options_set_filter_policy(table_opt, rocksdb_filterpolicy_create_bloom(10));
    rocksdb_options_set_block_based_table_factory(opt, table_opt);
    rocksdb_block_based_options_destroy(table_opt);
    rocksdb_cache_destroy(cache);
    db.c_opt = opt;
    db.c_ropt = rocksdb_readoptions_create();
    db.c_wopt = rocksdb_writeoptions_create();
    rocksdb_writeoptions_disable_WAL(db.c_wopt, 1);
    // A store that does not exist yet has one column family, default.
    char *err = NULL;
    size_t nlist = 0;
    bool exist = algo::FileQ(algo::DirFileJoin(live, "CURRENT"));
    char **list = exist ? rocksdb_list_column_families(opt, Zeroterm(live), &nlist, &err) : NULL;
    lib_rocksdb::colfam_RemoveAll();
    for (size_t i = 0; i < nlist; i++) {
        (void)ColfamAdd(algo::strptr(list[i]), NULL);
    }
    if (list) {
        rocksdb_list_column_families_destroy(list, nlist);
    }
    if (nlist == 0) {
        (void)ColfamAdd("default", NULL);
    }
    // RocksDB takes the names, options and handles as three arrays, one entry per column
    // family.
    i64 ncolfam = lib_rocksdb::colfam_N();
    algo::ByteAry arg;
    algo::aryptr<u8> argbuf = ary_AllocN(arg, i32(ncolfam * 3 * sizeof(void*)));
    const char **arg_name = (const char**)argbuf.elems;
    const rocksdb_options_t **arg_opt = (const rocksdb_options_t**)(arg_name + ncolfam);
    rocksdb_column_family_handle_t **arg_handle = (rocksdb_column_family_handle_t**)(arg_opt + ncolfam);
    ind_beg(lib_rocksdb::_db_colfam_curs, colfam, db) {
        arg_name[ind_curs(colfam).index] = Zeroterm(colfam.name);
        arg_opt[ind_curs(colfam).index] = opt;
        arg_handle[ind_curs(colfam).index] = NULL;
    }ind_end;
    if (!err) {
        db.c_rdb = rocksdb_open_column_families(opt, Zeroterm(live), int(ncolfam), arg_name, arg_opt, arg_handle, &err);
    }
    pthread_sigmask(SIG_SETMASK, &sigold, NULL);
    RdbCheck(err, "lib_rocksdb.open");
    ind_beg(lib_rocksdb::_db_colfam_curs, colfam, db) {
        colfam.c_handle = arg_handle[ind_curs(colfam).index];
    }ind_end;
    ind_beg(lib_rocksdb::_db_table_curs, table, db) {
        TableBind(table);
    }ind_end;
}

// Close RocksDB and free its options and column family handles, keeping the directory
// lock.  RocksDB writes the rows still only in memory to disk as it closes.  Every table
// loses its column family.
static void RdbClose() {
    lib_rocksdb::FDb &db = lib_rocksdb::_db;
    ind_beg(lib_rocksdb::_db_table_curs, table, db) {
        table.c_colfam = NULL;
    }ind_end;
    ind_beg(lib_rocksdb::_db_colfam_curs, colfam, db) {
        if (colfam.c_handle) {
            rocksdb_column_family_handle_destroy(colfam.c_handle);
        }
    }ind_end;
    lib_rocksdb::colfam_RemoveAll();
    rocksdb_close(db.c_rdb);
    rocksdb_readoptions_destroy(db.c_ropt);
    rocksdb_writeoptions_destroy(db.c_wopt);
    rocksdb_options_destroy(db.c_opt);
    db.c_rdb = NULL;
    db.c_ropt = NULL;
    db.c_wopt = NULL;
    db.c_opt = NULL;
}

// Remove the snap and restore subdirectories of the state directory, and the live one
// too when LIVE is set.
static void SubdirRemove(bool live) {
    lib_rocksdb::FDb &db = lib_rocksdb::_db;
    if (live) {
        algo::RemDirRecurse(algo::DirFileJoin(db.dir, "live"), true);
    }
    algo::RemDirRecurse(algo::DirFileJoin(db.dir, "snap"), true);
    algo::RemDirRecurse(algo::DirFileJoin(db.dir, "restore"), true);
}

// Close FILE, if open, and empty its name and offset.
static void ChunkfileClose(lib_rocksdb::Chunkfile &file) {
    algo_lib::fd_Cleanup(file.fd);
    file.name = "";
    file.offset = 0;
}

// Lock the state directory DIR for a store with a block cache of CACHE_MB megabytes and
// a memtable of MEMTABLE_MB megabytes, 0 for RocksDB's default, and remember them so a
// reopen uses them again.  DISPOSE marks a store that Close deletes, and such a store
// starts empty.  The lock is a file lock in DIR, held until the store closes, so a
// directory that another process's store holds ends this one.  The snap and restore
// subdirectories a crash left are removed, and with DISPOSE the live one too.  A store
// that is open ends the process.
static void DirLock(algo::strptr dir, u32 cache_mb, u32 memtable_mb, bool dispose) {
    lib_rocksdb::FDb &db = lib_rocksdb::_db;
    tempstr dir_copy(dir);
    vrfy(!db.c_rdb, tempstr() << "lib_rocksdb.open_twice" << Keyval("dir", dir_copy) << Keyval("open", db.dir));
    db.dir = dir_copy;
    db.cache_mb = cache_mb;
    db.memtable_mb = memtable_mb;
    db.dispose = dispose;
    algo::CreateDirRecurse(db.dir);
    vrfy(algo_lib::LockFileInit(db.lockfile, algo::DirFileJoin(db.dir, "lock"), algo::FailokQ(true)),
         tempstr() << "lib_rocksdb.dir_busy" << Keyval("dir", db.dir) << Keyval("err", algo_lib::DetachBadTags())
         << Keyval("comment", "another process holds this state directory"));
    SubdirRemove(dispose);
}

// Open the store in DIR's live subdirectory with a block cache of CACHE_MB megabytes and
// RocksDB's default memtable, keeping the rows the last run wrote, and bind every declared
// table.  The memtable stays at the default because the ctxledger store read 15-35% slower
// at p50 with the 16 MB one that CkptOpen sets.  DIR stays locked until Close.  A DIR another process holds, a store already
// open, a declared table whose stored kind differs, or a RocksDB error ends the process.
void lib_rocksdb::Open(algo::strptr dir, u32 cache_mb) {
    DirLock(dir, cache_mb, 0, false);
    RdbOpen();
    verblog("lib_rocksdb.open" << Keyval("dir", lib_rocksdb::_db.dir) << Keyval("cache_mb", cache_mb));
}

// Close the store, free its options and column family handles, and release the lock on
// the state directory, whose lock file goes with it.  RocksDB writes the rows still only
// in memory to disk as it closes, so the next Open finds every row written before the
// Close.  With dispose set, Close deletes the store: it removes the live, snap and
// restore subdirectories while it holds the lock, then the state directory when nothing
// else is left in it.  The table declaration stays, so the next Open serves the same
// tables.  The open upload and restore files close.  A store that is not open is left
// alone.
void lib_rocksdb::Close() {
    lib_rocksdb::FDb &db = lib_rocksdb::_db;
    if (db.c_rdb) {
        ChunkfileClose(db.upload);
        ChunkfileClose(db.restore);
        RdbClose();
        if (db.dispose) {
            SubdirRemove(true);
        }
        algo::Refurbish(db.lockfile);
        if (db.dispose) {
            (void)rmdir(Zeroterm(db.dir));
        }
        verblog("lib_rocksdb.close" << Keyval("dir", db.dir) << Keyval("dispose", db.dispose));
    }
}

// Replace the live store with the RocksDB files that a restore filled into the restore
// subdirectory: the store closes, the live subdirectory is removed, restore is renamed
// to live, and the store opens again, binding every declared table to the new files.  The
// directory lock is held throughout, so no other process opens the directory halfway.  A
// store that is not open, an error renaming, or a declared table whose stored kind differs
// ends the process.
static void LiveReplace() {
    lib_rocksdb::FDb &db = lib_rocksdb::_db;
    vrfy(db.c_rdb, tempstr() << "lib_rocksdb.replace_closed" << Keyval("comment", "a restore installs into the open store"));
    tempstr from(algo::DirFileJoin(db.dir, "restore"));
    tempstr live(algo::DirFileJoin(db.dir, "live"));
    RdbClose();
    algo::RemDirRecurse(live, true);
    errno_vrfy(rename(Zeroterm(from), Zeroterm(live)) == 0, tempstr() << "lib_rocksdb.restore_rename"
               << Keyval("from", from) << Keyval("to", live));
    RdbOpen();
}

// Close the store as the process exits, so a store the app left open writes its rows to
// disk, or is deleted when dispose is set, and releases its directory lock.  The generated
// uninit of lib_rocksdb's FDb calls this after the app's Main returns.
void lib_rocksdb::c_rdb_Cleanup() {
    lib_rocksdb::Close();
}

// Declare a table named NAME whose rows are of KIND, and return it.  The table's rows
// live in the column family named NAME, and the app may declare it before or after Open.
// On an open store the call finds or creates the column family.  When the store holds the
// table already, its stored kind must equal KIND, or the process ends; a new table
// records it.  The returned row never moves, so the app may keep a reference to it.  An
// empty name, the name default, which holds the metadata, or a name declared twice ends
// the process.
lib_rocksdb::FTable &lib_rocksdb::TableAdd(algo::strptr name, lib_rocksdb::Kind kind) {
    vrfy(name != "" && name != "default", tempstr() << "lib_rocksdb.bad_table_name" << Keyval("name", name)
         << Keyval("comment", "a table name is not empty, and default holds the metadata"));
    vrfy(!lib_rocksdb::ind_table_Find(name), tempstr() << "lib_rocksdb.table_twice" << Keyval("name", name)
         << Keyval("comment", "a table is declared once"));
    lib_rocksdb::FTable &table = lib_rocksdb::table_Alloc();
    table.name = name;
    table.kind = kind;
    (void)lib_rocksdb::table_XrefMaybe(table);
    if (lib_rocksdb::_db.c_rdb) {
        TableBind(table);
    }
    return table;
}

// Set VAL to the value stored under rkey in the column family of TABLE and return true.
// When rkey has no value, VAL is emptied and the return is false.
static bool ReadRkey(lib_rocksdb::FTable &table, algo::ByteAry &val) {
    algo::ByteAry &rkey = lib_rocksdb::_db.rkey;
    char *err = NULL;
    size_t vlen = 0;
    char *v = rocksdb_get_cf(lib_rocksdb::_db.c_rdb, lib_rocksdb::_db.c_ropt, GetHandle(table), (const char*)rkey.ary_elems, ary_N(rkey), &vlen, &err);
    RdbCheck(err, "lib_rocksdb.get");
    bool found = v != NULL;
    ary_RemoveAll(val);
    if (found) {
        ary_Addary(val, algo::memptr((u8*)v, vlen));
    }
    rocksdb_free(v);
    return found;
}

// Return true when the open store is near RocksDB's write stop: RocksDB stops
// or delays writes now, or a column family holds two memtables that wait for
// their flush.  A closed store is never near it.
static bool WritePressureQ() {
    lib_rocksdb::FDb &db = lib_rocksdb::_db;
    bool ret = false;
    if (db.c_rdb) {
        uint64_t stop = 0;
        uint64_t delay = 0;
        (void)rocksdb_property_int(db.c_rdb, "rocksdb.is-write-stopped", &stop);
        (void)rocksdb_property_int(db.c_rdb, "rocksdb.actual-delayed-write-rate", &delay);
        ret = stop != 0 || delay != 0;
        ind_beg(lib_rocksdb::_db_colfam_curs, colfam, db) {
            uint64_t nimm = 0;
            if (colfam.c_handle) {
                (void)rocksdb_property_int_cf(db.c_rdb, colfam.c_handle, "rocksdb.num-immutable-mem-table", &nimm);
            }
            ret = ret || nimm >= 2;
        }ind_end;
    }
    return ret;
}

// Return the number of flush and compaction failures RocksDB has counted since
// the store opened, or 0 when the store is closed.
static u64 GetBackgroundErrorN() {
    uint64_t ret = 0;
    if (lib_rocksdb::_db.c_rdb) {
        (void)rocksdb_property_int(lib_rocksdb::_db.c_rdb, "rocksdb.background-errors", &ret);
    }
    return u64(ret);
}

// Hold the client's input when HOLD is set, and release it when it is not.  A
// hold arms the step input_hold, which releases it, and records how many
// background errors RocksDB had counted when it began.  The hold and the
// release each log a line on the slowness log category, the release with the
// hold's length, so a hold that never ends is visible as a hold with no
// release.
static void InputHoldSet(bool hold) {
    lib_rocksdb::FDb &db = lib_rocksdb::_db;
    if (hold) {
        db.hold_beg = algo::CurrSchedTime();
        db.hold_nerr = GetBackgroundErrorN();
        lib_rocksdb::input_hold_SetDelay(algo::ToSchedTime(0.01));
    }
    prlog_cat(algo_lib_logcat_slowness, "lib_rocksdb.input_hold"
              << Keyval("dir", db.dir)
              << Keyval("hold", hold)
              << Keyval("ms", hold ? i64(0) : i64(algo::ElapsedSecs(db.hold_beg, algo::CurrSchedTime()) * 1000))
              << Keyval("comment", hold ? "input waits for RocksDB's flushes" : "input waited for RocksDB's flushes"));
    db.input_hold = hold;
    lib_x2cli::ReadPause(hold);
}

// Finish a write of NBYTE bytes that began at START and that the RocksDB call
// TAG made.  A write that kept the main loop for a second or more is logged on
// the slowness log category, since every step waited for it.  Then input is
// held when the store nears RocksDB's write stop.
//
// Take a reader whose input arrives faster than RocksDB flushes its
// memtables, as when a restored store compacts on a slow disk.  The memtables
// fill, and RocksDB then stops writes until a flush finishes.  A write blocks
// the main loop for as long as the disk takes, the client sends no heartbeat,
// and the gateway closes the connection.  So the store stops taking input while
// it still has room.  RocksDB delays writes at three memtables that wait for
// their flush and stops them at four (RdbOpen), and the hold comes at two.
//
// Each test of the pressure takes RocksDB's DB mutex, which a flush or a
// compaction thread may hold, so the store tests after a quarter of a
// memtable's bytes rather than after every write.  A memtable switches only
// once its bytes are written, so between two tests a column family switches at
// most once, and the input that brought on the hold finishes short of the stop.
// NOTE: one input whose writes exceed a memtable can switch a column family twice,
// reach the stop and block the loop for a flush; lib_rocksdb.write_stall names that write.
static void WriteEnd(algo::SchedTime start, algo::strptr tag, i64 nbyte) {
    lib_rocksdb::FDb &db = lib_rocksdb::_db;
    i64 ms = i64(algo::ElapsedSecs(start, algo::CurrSchedTime()) * 1000);
    if (ms >= 1000) {
        prlog_cat(algo_lib_logcat_slowness, "lib_rocksdb.write_stall"
                  << Keyval("dir", db.dir)
                  << Keyval("call", tag)
                  << Keyval("ms", ms)
                  << Keyval("comment", "a RocksDB write held the main loop"));
    }
    db.write_nbyte += u64(nbyte);
    u64 memtable = u64(db.memtable_mb > 0 ? db.memtable_mb : 64) << 20;
    if (!db.input_hold && db.write_nbyte >= memtable / 4) {
        db.write_nbyte = 0;
        if (WritePressureQ()) {
            InputHoldSet(true);
        }
    }
}

// Store VAL under rkey in the column family of TABLE, replacing what it held.
static void WriteRkey(lib_rocksdb::FTable &table, algo::memptr val) {
    algo::ByteAry &rkey = lib_rocksdb::_db.rkey;
    char *err = NULL;
    algo::SchedTime start = algo::CurrSchedTime();
    rocksdb_put_cf(lib_rocksdb::_db.c_rdb, lib_rocksdb::_db.c_wopt, GetHandle(table), (const char*)rkey.ary_elems, ary_N(rkey), (const char*)val.elems, val.n_elems, &err);
    RdbCheck(err, "lib_rocksdb.put");
    WriteEnd(start, "put", ary_N(rkey) + val.n_elems);
}

// Delete what rkey holds in the column family of TABLE.
static void DeleteRkey(lib_rocksdb::FTable &table) {
    algo::ByteAry &rkey = lib_rocksdb::_db.rkey;
    char *err = NULL;
    algo::SchedTime start = algo::CurrSchedTime();
    rocksdb_delete_cf(lib_rocksdb::_db.c_rdb, lib_rocksdb::_db.c_wopt, GetHandle(table), (const char*)rkey.ary_elems, ary_N(rkey), &err);
    RdbCheck(err, "lib_rocksdb.del");
    WriteEnd(start, "del", ary_N(rkey));
}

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
void lib_rocksdb::input_hold_Step() {
    lib_rocksdb::FDb &db = lib_rocksdb::_db;
    u64 nerr = GetBackgroundErrorN();
    vrfy(nerr <= db.hold_nerr, tempstr() << "lib_rocksdb.background_error"
         << Keyval("dir", db.dir)
         << Keyval("nerr", nerr - db.hold_nerr)
         << Keyval("comment", "a RocksDB flush or compaction failed while input was held; the RocksDB LOG in the store names it"));
    if (!WritePressureQ()) {
        InputHoldSet(false);
    }
}

// Set VAL to the value of KEY in the value table TABLE and return true.  When KEY has no
// value, VAL is emptied and the return is false.
bool lib_rocksdb::Get(lib_rocksdb::FTable &table, algo::strptr key, algo::ByteAry &val) {
    KindCheck(table, lib_rocksdb_Kind_value, "Get");
    RkeySet(table, key, "");
    return ReadRkey(table, val);
}

// Set the value of KEY in the value table TABLE to VAL, replacing any value it had.
void lib_rocksdb::Put(lib_rocksdb::FTable &table, algo::strptr key, algo::memptr val) {
    KindCheck(table, lib_rocksdb_Kind_value, "Put");
    RkeySet(table, key, "");
    WriteRkey(table, val);
}

// Delete KEY from TABLE, which may be of any kind: the value of a value table, or every
// entry of a map table.  A map loses its entries in one range delete, so the call costs
// the same for any number of entries.  A key with nothing stored is left as it is.
void lib_rocksdb::Del(lib_rocksdb::FTable &table, algo::strptr key) {
    RkeySet(table, key, "");
    if (table.kind == lib_rocksdb_Kind_map) {
        algo::ByteAry &rkey = lib_rocksdb::_db.rkey;
        algo::ByteAry end;
        KeyEndSet(end, key);
        char *err = NULL;
        algo::SchedTime start = algo::CurrSchedTime();
        rocksdb_delete_range_cf(lib_rocksdb::_db.c_rdb, lib_rocksdb::_db.c_wopt, GetHandle(table), (const char*)rkey.ary_elems, ary_N(rkey), (const char*)end.ary_elems, ary_N(end), &err);
        RdbCheck(err, "lib_rocksdb.del_range");
        WriteEnd(start, "del_range", ary_N(rkey) + ary_N(end));
    } else {
        DeleteRkey(table);
    }
}

// Set VAL to the value of the entry MAPKEY of KEY in the map table TABLE and return true.
// When the entry does not exist, VAL is emptied and the return is false.
bool lib_rocksdb::MapGet(lib_rocksdb::FTable &table, algo::strptr key, algo::strptr mapkey, algo::ByteAry &val) {
    KindCheck(table, lib_rocksdb_Kind_map, "MapGet");
    RkeySet(table, key, mapkey);
    return ReadRkey(table, val);
}

// Set the value of the entry MAPKEY of KEY in the map table TABLE to VAL, replacing any
// value it had.  A map key is any bytes, and the entries of a key sort in byte order of
// their map keys.
void lib_rocksdb::MapPut(lib_rocksdb::FTable &table, algo::strptr key, algo::strptr mapkey, algo::memptr val) {
    KindCheck(table, lib_rocksdb_Kind_map, "MapPut");
    RkeySet(table, key, mapkey);
    WriteRkey(table, val);
}

// Delete the entry MAPKEY of KEY in the map table TABLE.  An entry that does not exist is
// left as it is.
void lib_rocksdb::MapDel(lib_rocksdb::FTable &table, algo::strptr key, algo::strptr mapkey) {
    KindCheck(table, lib_rocksdb_Kind_map, "MapDel");
    RkeySet(table, key, mapkey);
    DeleteRkey(table);
}

// Return VAL as a map key of eight big-endian bytes.  Such map keys sort as their numbers
// do, so a stream position makes a map key that the map cursor walks in position order.
tempstr lib_rocksdb::EncodeMapkeyU64(u64 val) {
    algo::ByteAry buf;
    algo::EncodeBEU64(buf, val);
    tempstr ret;
    ret << algo::strptr((char*)buf.ary_elems, ary_N(buf));
    return ret;
}

// Stand ENTRY on the entry under its iterator, or mark it past the end when the iterator
// has left the bounds or ENTRY has handed out its limit.  An error of the iterator ends
// the process.
static void MapentryLoad(lib_rocksdb::Mapentry &entry) {
    bool valid = false;
    if (entry.limit == 0 || entry.nout < entry.limit) {
        valid = rocksdb_iter_valid(entry.c_iter);
    }
    size_t klen = 0;
    size_t vlen = 0;
    const char *k = valid ? rocksdb_iter_key(entry.c_iter, &klen) : NULL;
    const char *v = valid ? rocksdb_iter_value(entry.c_iter, &vlen) : NULL;
    entry.mapkey = valid ? algo::strptr(k + entry.prefix_n, i32(klen) - entry.prefix_n) : algo::strptr();
    entry.val = algo::memptr((u8*)v, i32(vlen));
    entry.valid = valid;
    char *err = NULL;
    rocksdb_iter_get_error(entry.c_iter, &err);
    RdbCheck(err, "lib_rocksdb.map_curs");
}

// Destroy the iterator of ENTRY, then the read options that hold its bounds.  The
// generated uninit of Mapentry calls this, so a map cursor frees both as it goes out of
// scope.  The bound bytes, fields of ENTRY too, are freed after it, so they outlive the
// iterator.
void lib_rocksdb::c_iter_Cleanup(lib_rocksdb::Mapentry &entry) {
    if (entry.c_iter) {
        rocksdb_iter_destroy(entry.c_iter);
    }
    if (entry.c_ropt) {
        rocksdb_readoptions_destroy(entry.c_ropt);
    }
}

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
void lib_rocksdb::Map_curs_Reset(lib_rocksdb::Map_curs &curs, lib_rocksdb::FTable &table, algo::strptr key, lib_rocksdb::Dir dir, algo::strptr lower DFLTVAL(""), u32 limit DFLTVAL(0)) {
    lib_rocksdb::Mapentry &entry = curs.E;
    KindCheck(table, lib_rocksdb_Kind_map, "Map_curs");
    rocksdb_column_family_handle_t *handle = GetHandle(table);
    RkeySet(table, key, lower);
    ary_RemoveAll(entry.lower);
    ary_Addary(entry.lower, ary_Getary(lib_rocksdb::_db.rkey));
    KeyEndSet(entry.upper, key);
    entry.prefix_n = 1 + key.n_elems;
    entry.dir = dir;
    entry.limit = limit;
    entry.nout = 0;
    entry.c_ropt = rocksdb_readoptions_create();
    rocksdb_readoptions_set_iterate_lower_bound(entry.c_ropt, (const char*)entry.lower.ary_elems, ary_N(entry.lower));
    rocksdb_readoptions_set_iterate_upper_bound(entry.c_ropt, (const char*)entry.upper.ary_elems, ary_N(entry.upper));
    entry.c_iter = rocksdb_create_iterator_cf(lib_rocksdb::_db.c_rdb, entry.c_ropt, handle);
    if (value_GetEnum(dir) == lib_rocksdb_Dir_down) {
        rocksdb_iter_seek_to_last(entry.c_iter);
    } else {
        rocksdb_iter_seek_to_first(entry.c_iter);
    }
    MapentryLoad(entry);
}

// Step CURS to the next entry in its direction: the next larger map key up, or the next
// smaller one down.  Once CURS has handed out its limit, the iterator stays where it is.
void lib_rocksdb::Map_curs_Next(lib_rocksdb::Map_curs &curs) {
    lib_rocksdb::Mapentry &entry = curs.E;
    entry.nout++;
    bool step = entry.limit == 0 || entry.nout < entry.limit;
    bool down = value_GetEnum(entry.dir) == lib_rocksdb_Dir_down;
    if (step && down) {
        rocksdb_iter_prev(entry.c_iter);
    } else if (step) {
        rocksdb_iter_next(entry.c_iter);
    }
    MapentryLoad(entry);
}

// Return the path of the file NAME in the subdirectory SUB of the state directory.
static tempstr GetStatePath(algo::strptr sub, algo::strptr name) {
    return algo::DirFileJoin(algo::DirFileJoin(lib_rocksdb::_db.dir, sub), name);
}

// End the process when NAME, a file name a snapshot record carries, is not a plain name
// inside the restore directory: it is empty, ".", or holds a slash or "..".  The name
// comes off the stream, so a name such as ../live/CURRENT would write outside the restore
// directory.
static void FileNameCheck(algo::strptr name) {
    bool ok = ch_N(name) > 0 && name != "." && algo::FindChar(name, '/') == -1 && algo::FindStr(name, "..") == -1;
    vrfy(ok, tempstr() << "lib_rocksdb.bad_file_name" << Keyval("name", name)
         << Keyval("comment", "a snapshot file name is one name inside the store's directory"));
}

// Open NAME in the snap subdirectory as the upload file (FDb.upload), at offset 0.  An
// empty NAME leaves no file open.  A name too long for a chunk record ends the process.
static void UploadOpen(algo::strptr name) {
    lib_rocksdb::FDb &db = lib_rocksdb::_db;
    algo::Smallstr50 limit;
    vrfy(ch_N(name) <= ch_Max(limit), tempstr() << "lib_rocksdb.file_name_too_long"
         << Keyval("name", name) << Keyval("max", ch_Max(limit)));
    ChunkfileClose(db.upload);
    db.upload.name = name;
    if (name != "") {
        db.upload.fd.fd = algo::OpenFile(GetStatePath("snap", name), algo::FileFlags(algo_FileFlags_read | algo_FileFlags__throw));
    }
}

// Return the snap file that the upload publishes after PREV, or an empty name after the
// last file.  CURRENT goes first (SnapChunkRead needs it), and the other files follow in
// name order.
static tempstr SnapNext(algo::strptr prev) {
    tempstr ret;
    ind_beg(algo::Dir_curs, entry, GetStatePath("snap", "*")) {
        algo::strptr name(entry.filename);
        bool after = prev == "CURRENT" || algo::strptr_Lt(prev, name);
        bool first = ret == "" || algo::strptr_Lt(name, ret);
        if (S_ISREG(entry.mode) && name != "CURRENT" && after && first) {
            ret = name;
        }
    }ind_end;
    return ret;
}

// Copy the open store into the snap subdirectory, and open its first file for the upload.
// RocksDB flushes the memtable and hard-links the files, so the copy holds every row
// written so far.  An old snap directory is removed first, because RocksDB refuses a
// target that exists.
static void SnapTake() {
    lib_rocksdb::FDb &db = lib_rocksdb::_db;
    algo::SchedTime start = algo::CurrSchedTime();
    tempstr snap(algo::DirFileJoin(db.dir, "snap"));
    algo::RemDirRecurse(snap, true);
    char *err = NULL;
    rocksdb_checkpoint_t *checkpoint = rocksdb_checkpoint_object_create(db.c_rdb, &err);
    RdbCheck(err, "lib_rocksdb.copy_object");
    rocksdb_checkpoint_create(checkpoint, Zeroterm(snap), 0, &err);
    rocksdb_checkpoint_object_destroy(checkpoint);
    RdbCheck(err, "lib_rocksdb.copy_create");
    UploadOpen("CURRENT");
    prlog("lib_rocksdb.snap_take"
          << Keyval("dir", db.dir)
          << Keyval("ms", i64(algo::ElapsedSecs(start, algo::CurrSchedTime()) * 1000)));
}

// Build the next chunk record of the upload file in msgbuf, and return it: at most
// chunk_size bytes from the file's offset.  The read leaves the file's position alone, so
// a chunk the pass has no room for is built again on the next pass.  RocksDB never
// rewrites a file of the copy, so its size stays as at the take.  The read keeps the page
// cache, because a snap file is a hard link to a live SST file and shares its pages.  A
// read error ends the process.
static x2::StateChunkMsg &SnapChunkBuild() {
    lib_rocksdb::FDb &db = lib_rocksdb::_db;
    lib_rocksdb::Chunkfile &file = db.upload;
    ary_RemoveAll(db.chunk);
    algo::aryptr<u8> buf = ary_AllocN(db.chunk, i32(db.chunk_size));
    ssize_t nread = pread(file.fd.fd.value, buf.elems, db.chunk_size, off_t(file.offset));
    errno_vrfy(nread >= 0, tempstr() << "lib_rocksdb.read_fail" << Keyval("file", file.name) << Keyval("offset", file.offset));
    x2::StateChunkMsg *ret = lib_rocksdb::StateChunkMsg_FmtByteAry(db.msgbuf, file.name, file.offset, algo::aryptr<char>((char*)buf.elems, i32(nread)));
    vrfy(ret, tempstr() << "lib_rocksdb.snap_record_too_long" << Keyval("len", ary_N(db.msgbuf)));
    return *ret;
}

// Publish the chunk record CHUNK of the upload file, which SnapChunkBuild built.  The
// chunk after the last byte is empty: it closes the file, and the next file opens
// (SnapNext).
static void SnapChunkPublish(x2::StateChunkMsg &chunk) {
    lib_rocksdb::Chunkfile &file = lib_rocksdb::_db.upload;
    u32 nbyte = data_N(chunk);
    lib_x2cli::CkptPublishSnap(&Castbase(chunk));
    file.offset += nbyte;
    if (nbyte == 0) {
        UploadOpen(SnapNext(file.name));
    }
}

// Publish the manifest, which counts the files of the copy, and remove the copy.  Call
// once every file has closed.
static void SnapManifestPublish() {
    lib_rocksdb::FDb &db = lib_rocksdb::_db;
    u32 nfile = 0;
    u64 nbyte = 0;
    ind_beg(algo::Dir_curs, entry, GetStatePath("snap", "*")) {
        if (S_ISREG(entry.mode)) {
            nfile++;
            nbyte += u64(entry.size);
        }
    }ind_end;
    x2::StateManifestMsg manifest;
    manifest.nfile = nfile;
    lib_x2cli::CkptPublishSnap(&Castbase(manifest));
    algo::RemDirRecurse(algo::DirFileJoin(db.dir, "snap"), true);
    prlog("lib_rocksdb.snap"
          << Keyval("dir", db.dir)
          << Keyval("ntable", lib_rocksdb::table_N())
          << Keyval("nfile", nfile)
          << Keyval("nbyte", nbyte));
}

// h_ckpt_snap hook: publish one pass of a snapshot of the open store DB.  The first call
// of a run takes the copy (SnapTake) before it asks CkptSnapRoomQ, because the copy holds
// the state at the cut.  Each call publishes chunks while CkptSnapRoomQ admits the next
// one, then passes the refused chunk's size to CkptSnapMore.  The call that closes the
// last file publishes the manifest, and lib_x2cli then closes the run.  No call waits.  A
// closed store or a disk error ends the process.
//
// A crash or kill during the upload leaves a run with no x2.SnapEndMsg.  lib_x2cli holds
// the take's cut until the close, so the cut names the last closed run, and the restart
// restores that run; its open removes the dead process's snap directory.  The library
// installs no h_ckpt_reset, because a lost connection ends the process.
static void SnapWrite(lib_rocksdb::FDb &db, lib_x2cli::FCkptstream &) {
    vrfy(db.c_rdb, tempstr() << "lib_rocksdb.snap_closed" << Keyval("comment", "a snapshot reads the open store"));
    if (db.upload.name == "") {
        SnapTake();
    }
    x2::StateChunkMsg *chunk = &SnapChunkBuild();
    while (chunk && lib_x2cli::CkptSnapRoomQ(chunk->length)) {
        SnapChunkPublish(*chunk);
        chunk = db.upload.name != "" ? &SnapChunkBuild() : NULL;
    }
    if (chunk) {
        lib_x2cli::CkptSnapMore(chunk->length);
    } else {
        SnapManifestPublish();
    }
}

// Append the bytes of the chunk record MSG to its file under the restore directory, which
// the file's first chunk creates.  A file's chunks arrive in order from offset 0, and its
// last chunk carries no bytes and closes it, so every chunk past offset 0 continues the
// open file (FDb.restore) at the bytes it holds.  A lost, repeated or reordered chunk
// ends the process.  A closed file takes no more bytes.
//
// A lost connection can cut a restore short, and the resume after the reconnect feeds a
// snapshot from its first record, the same one or a newer one when a twin moved the cut.
// The files of the cut run are still in the restore directory, so a chunk at offset 0
// opens a new run and first empties the restore directory when a file is still open or
// its own file exists, because a run carries each file once.  Every run starts with
// CURRENT, so a file whose closing chunk was lost empties the restore, and the
// manifest's count refuses it.
static void SnapChunkRead(x2::StateChunkMsg &msg) {
    lib_rocksdb::FDb &db = lib_rocksdb::_db;
    lib_rocksdb::Chunkfile &file = db.restore;
    algo::strptr name(msg.name);
    FileNameCheck(name);
    tempstr restore(algo::DirFileJoin(db.dir, "restore"));
    tempstr path(algo::DirFileJoin(restore, name));
    if (msg.offset == 0 && (file.name != "" || algo::FileQ(path))) {
        algo::RemDirRecurse(restore, true);
    }
    vrfy(msg.offset == 0 || algo::strptr(file.name) == name, tempstr() << "lib_rocksdb.chunk_file"
         << Keyval("name", name)
         << Keyval("offset", msg.offset)
         << Keyval("open", file.name)
         << Keyval("comment", "only the open file continues past offset 0"));
    vrfy(msg.offset == 0 || msg.offset == file.offset, tempstr() << "lib_rocksdb.chunk_offset"
         << Keyval("name", name)
         << Keyval("offset", msg.offset)
         << Keyval("size", file.offset)
         << Keyval("comment", "a chunk starts where the file's bytes so far end"));
    if (msg.offset == 0) {
        algo::CreateDirRecurse(restore);
        ChunkfileClose(file);
        file.name = name;
        file.fd.fd = algo::OpenFile(path, algo::FileFlags(algo_FileFlags_append | algo_FileFlags__throw));
    }
    algo::aryptr<char> data(data_Getary(msg));
    algo::WriteFileX(file.fd.fd, algo::memptr((u8*)data.elems, data.n_elems));
    file.offset += u64(data.n_elems);
    if (data.n_elems == 0) {
        ChunkfileClose(file);
    }
}

// Check the restored files against the manifest record MSG, then install them as the live
// store (LiveReplace).  Every file must have closed, and the restore directory must hold
// as many files as the manifest counts, or the process ends.  One log line gives the
// files, the bytes and the time the install took.
static void SnapManifestRead(x2::StateManifestMsg &msg) {
    lib_rocksdb::FDb &db = lib_rocksdb::_db;
    u32 nfile = 0;
    u64 nbyte = 0;
    ind_beg(algo::Dir_curs, entry, GetStatePath("restore", "*")) {
        nfile++;
        nbyte += entry.size;
    }ind_end;
    vrfy(db.restore.name == "" && nfile == msg.nfile, tempstr() << "lib_rocksdb.restore_files"
         << Keyval("listed", msg.nfile)
         << Keyval("restored", nfile)
         << Keyval("open", db.restore.name)
         << Keyval("comment", "a file lacks its closing chunk, or the restore holds another count of files"));
    algo::SchedTime start = algo::CurrSchedTime();
    LiveReplace();
    prlog("lib_rocksdb.restore"
          << Keyval("dir", db.dir)
          << Keyval("nfile", nfile)
          << Keyval("nbyte", nbyte)
          << Keyval("ms", i64(algo::ElapsedSecs(start, algo::CurrSchedTime()) * 1000)));
}

// h_ckpt_state hook: restore the store from MSG, one record of a snapshot that SnapWrite
// wrote.  A chunk record is appended to its file under the restore directory, and the
// manifest record installs the files.  Records of any other type are left alone.  Feed
// every record of one snapshot, in order, and the store holds the snapshot's rows once the
// manifest returns.  A record that does not fit the snapshot so far ends the process, and
// the live store is untouched until the manifest has checked every file.
static void SnapRead(lib_rocksdb::FDb &, ams::MsgHeader &msg) {
    x2::StateChunkMsg *chunk = x2::StateChunkMsg_Castdown(msg);
    x2::StateManifestMsg *manifest = x2::StateManifestMsg_Castdown(msg);
    if (chunk) {
        SnapChunkRead(*chunk);
    } else if (manifest) {
        SnapManifestRead(*manifest);
    }
}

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
void lib_rocksdb::CkptOpen(algo::strptr dir DFLTVAL(""), u32 cache_mb DFLTVAL(0)) {
    lib_x2cli::FCkpt *ckpt = lib_x2cli::_db.c_ckpt;
    tempstr path(dir);
    if (path == "") {
        vrfy(ckpt && ckpt->c_snap, "lib_rocksdb.ckpt_no_state  comment:'call CkptOpen after lib_x2cli::CkptInit, or name a directory'");
        algo::strptr state(ckpt->c_snap->name);
        path << algo::DirFileJoin("temp/rocksdb", algo::StartsWithQ(state, "/") ? algo::ch_RestFrom(state, 1) : state);
    }
    if (ckpt) {
        ckpt->state_held = true;
    }
    DirLock(path, cache_mb > 0 ? cache_mb : 64, 16, true);
    RdbOpen();
    lib_x2cli::h_ckpt_snap_Set2(lib_rocksdb::_db, SnapWrite);
    lib_x2cli::h_ckpt_state_Set2(lib_rocksdb::_db, SnapRead);
    verblog("lib_rocksdb.ckpt_open" << Keyval("dir", lib_rocksdb::_db.dir) << Keyval("cache_mb", lib_rocksdb::_db.cache_mb));
}
