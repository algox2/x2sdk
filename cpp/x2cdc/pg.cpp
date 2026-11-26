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
// Target: x2cdc (exe) -- X2 - Change data capture: a Postgres log into an x2 stream
// Exceptions: yes
// Source: cpp/x2cdc/pg.cpp
//
// The source side: a Postgres logical replication connection and the decoding of
// the pgoutput messages it carries.  The run connects with replication=database,
// creates its slot when missing, and starts replication at the position the stream
// holds through; Postgres then sends every committed transaction past it in commit
// order.  An insert is an insert, an update is a replace carrying the whole row, a
// delete is a del naming the key, each as an x2.SsimMsg row; a commit becomes an
// x2.CdcSrcpos row.  A table's columns reach the stream as schema rows whenever
// they differ from what the stream last said.  A row's tuple is headed by the
// table's schema-qualified name, and its attributes are the columns, the replica
// identity first so the first attribute is the key.  A null column is absent.

#include "include/algo.h"
#include "include/x2cdc.h"
#include <libpq-fe.h>

// Microseconds from the Unix epoch to the Postgres epoch, 2000-01-01.
static const i64 pg_epoch_usec = 946684800LL * 1000000LL;

// The replication connection, or NULL before PgStart.
static PGconn *PgConn() {
    return (PGconn*)x2cdc::_db.pg;
}

// Return the byte at the front of BUF and remove it.  An empty BUF reads as
// zero.
static u8 PgReadU8(algo::strptr &buf) {
    u8 ret = 0;
    if (elems_N(buf) >= 1) {
        ret = u8(buf.elems[0]);
        buf = algo::RestFrom(buf, 1);
    }
    return ret;
}

// Return the big-endian integer of NBYTE bytes at the front of BUF and remove
// them.  A BUF shorter than NBYTE reads what it holds.
static u64 PgReadInt(algo::strptr &buf, int nbyte) {
    u64 ret = 0;
    for (int i = 0; i < nbyte; i++) {
        ret = (ret << 8) | PgReadU8(buf);
    }
    return ret;
}

// Return the zero-terminated string at the front of BUF and remove it with its
// terminator.
static algo::strptr PgReadStr(algo::strptr &buf) {
    int len = algo::FindChar(buf, '\0');
    int n = len >= 0 ? len : elems_N(buf);
    algo::strptr ret = algo::FirstN(buf, n);
    buf = algo::RestFrom(buf, i32_Min(n + 1, elems_N(buf)));
    return ret;
}

// Append V to OUT as a big-endian integer of NBYTE bytes.
static void PgPutInt(algo::cstring &out, u64 v, int nbyte) {
    for (int i = nbyte - 1; i >= 0; i--) {
        out << char((v >> (8 * i)) & 0xff);
    }
}

// Return LSN as Postgres spells it, the high and low halves in hex.
static tempstr PgLsnStr(u64 lsn) {
    char buf[40];
    snprintf(buf, sizeof(buf), "%X/%X", u32(lsn >> 32), u32(lsn));
    return tempstr() << buf;
}

// Return the current time as a Postgres timestamp, microseconds from 2000-01-01.
static i64 PgNow() {
    return algo::CurrUnTime().value / algo::UNTIME_PER_USEC - pg_epoch_usec;
}

// Run SQL on the replication connection and return its result, which the caller
// clears.  A result of any status but WANT ends the run with the connection's
// error text.
static PGresult *PgExec(algo::strptr sql, ExecStatusType want) {
    PGresult *ret = PQexec(PgConn(), Zeroterm(tempstr() << sql));
    vrfy(PQresultStatus(ret) == want, tempstr() << "x2cdc.pg_error"
         << Keyval("sql", sql)
         << Keyval("err", algo::Trimmed(PQerrorMessage(PgConn()))));
    return ret;
}

// Return VALUE quoted as an SQL literal.
static tempstr PgLiteral(algo::strptr value) {
    char *lit = PQescapeLiteral(PgConn(), value.elems, value.n_elems);
    tempstr ret;
    ret << lit;
    PQfreemem(lit);
    return ret;
}

// Return VALUE quoted as an SQL identifier.
static tempstr PgIdent(algo::strptr value) {
    char *ident = PQescapeIdentifier(PgConn(), value.elems, value.n_elems);
    tempstr ret;
    ret << ident;
    PQfreemem(ident);
    return ret;
}

// Send the standby status: every transaction through flush_lsn is safe in x2, so
// the slot may release the log before it.  REPLY asks the source to answer with a
// keepalive.
static void PgSendStatus(bool reply) {
    if (PgConn() != NULL) {
        u64 lsn = x2cdc::_db.flush_lsn;
        algo::cstring msg;
        msg << 'r';
        PgPutInt(msg, lsn, 8);
        PgPutInt(msg, lsn, 8);
        PgPutInt(msg, lsn, 8);
        PgPutInt(msg, u64(PgNow()), 8);
        PgPutInt(msg, reply, 1);
        PQputCopyData(PgConn(), msg.ch_elems, msg.ch_n);
        PQflush(PgConn());
    }
}

// The standby status timer: report the flushed position once a second, which also
// keeps the source from timing the connection out.
static void PgStatusTimer() {
    PgSendStatus(false);
}

// The newest srcpos row read back at -acklevel is safe in x2: raise the position
// the source may release, and tell the source when it is connected.  This is the
// one position the slot hears as flushed: a position merely published would let
// Postgres recycle log that a lost connection kept out of the stream.
void x2cdc::PgConfirm() {
    if (_db.srcpos.lsn > _db.flush_lsn) {
        _db.flush_lsn = _db.srcpos.lsn;
        PgSendStatus(false);
    }
}

// Decode the TupleData at the front of BUF into the columns of REL: each column's
// text, whether it is null, and whether the source left an unchanged TOAST value
// out.
static void PgReadTuple(algo::strptr &buf, x2cdc::FRel &rel) {
    int ncol = int(PgReadInt(buf, 2));
    int i = 0;
    ind_beg(x2cdc::rel_zd_col_curs, col, rel) {
        u8 kind = i < ncol ? PgReadU8(buf) : 'n';
        ch_RemoveAll(col.value);
        col.isnull = kind == 'n';
        col.unchanged = kind == 'u';
        if (kind == 't' || kind == 'b') {
            int len = int(PgReadInt(buf, 4));
            col.value = algo::FirstN(buf, len);
            buf = algo::RestFrom(buf, i32_Min(len, elems_N(buf)));
        }
        i++;
    }ind_end;
}

// Return the name of the attribute that carries REL's key when the table's replica
// identity has two or more columns: the key columns' names joined by a slash.  An
// identity of one column returns an empty string, since that column is the key.
static tempstr PgKeyName(x2cdc::FRel &rel) {
    tempstr ret;
    int nkey = 0;
    ind_beg(x2cdc::rel_zd_col_curs, col, rel) {
        if (col.key) {
            ret << (nkey > 0 ? "/" : "") << col.name;
            nkey++;
        }
    }ind_end;
    if (nkey < 2) {
        ch_RemoveAll(ret);
    }
    return ret;
}

// Return the tuple of REL's decoded columns, headed by the table's name.  An
// x2.SsimMsg is keyed by its first attribute, so that attribute has to identify
// the row.  With a one-column identity the key column comes first.  With two or
// more, the first attribute is named by REL's keyname and holds the key columns as
// ssim attributes, so rows (1,1) and (1,2) of PRIMARY KEY (a,b) carry the keys
// "a:1  b:1" and "a:1  b:2" where the first column alone would give both the key
// 1.  The key columns follow, then the rest; KEYONLY keeps only the key.  A null
// column is left out.
static tempstr PgRowText(x2cdc::FRel &rel, bool keyonly) {
    algo::Tuple tuple;
    tuple.head.value = rel.table;
    if (ch_N(rel.keyname) > 0) {
        algo::Tuple key;
        ind_beg(x2cdc::rel_zd_col_curs, col, rel) {
            if (col.key && !col.isnull) {
                attr_Add(key, col.name, col.value);
            }
        }ind_end;
        tempstr keyvalue;
        keyvalue << key;
        attr_Add(tuple, rel.keyname, algo::Trimmed(keyvalue));
    }
    ind_beg(x2cdc::rel_zd_col_curs, col, rel) {
        if (col.key && !col.isnull) {
            attr_Add(tuple, col.name, col.value);
        }
    }ind_end;
    ind_beg(x2cdc::rel_zd_col_curs, col, rel) {
        if (!keyonly && !col.key && !col.isnull) {
            attr_Add(tuple, col.name, col.value);
        }
    }ind_end;
    tempstr ret;
    ret << tuple;
    return ret;
}

// True when a decoded column of REL left out an unchanged TOAST value, which
// leaves the row incomplete.
static bool PgUnchangedQ(x2cdc::FRel &rel) {
    bool ret = false;
    ind_beg(x2cdc::rel_zd_col_curs, col, rel) {
        ret = ret || col.unchanged;
    }ind_end;
    return ret;
}

// Publish the decoded row of REL with verb VERB.  A row missing an unchanged TOAST
// value cannot be published whole, and a replace must carry the whole row, so the
// run ends and says what the table needs.
static void PgPublishRow(x2cdc::FRel &rel, x2::SsimVerb verb) {
    bool del = verb == x2_SsimVerb_del;
    if (!del && PgUnchangedQ(rel)) {
        x2cdc::Fail(tempstr() << "table " << rel.table << " sent an update without its unchanged TOAST values; set REPLICA IDENTITY FULL on it");
    } else {
        x2cdc::PublishRow(verb, PgRowText(rel, del));
    }
}

// Return the schema row describing COL.
static tempstr PgColumnText(x2cdc::FCol &col) {
    x2::CdcColumn column;
    col_CopyOut(col, column);
    return tempstr() << column;
}

// Publish the schema of REL: the table row, then a row per column.
static void PgPublishSchema(x2cdc::FRel &rel) {
    x2::CdcTable table;
    table.table = rel.table;
    table.relid = rel.relid;
    x2cdc::PublishRow(x2::SsimVerb(x2_SsimVerb_replace), tempstr() << table);
    ind_beg(x2cdc::rel_zd_col_curs, col, rel) {
        x2cdc::PublishRow(x2::SsimVerb(x2_SsimVerb_replace), PgColumnText(col));
    }ind_end;
}

// Return the table a change names by the relation oid at the front of BUF,
// removing the oid.  The source describes a relation before its first change, so
// an unknown oid ends the run.
static x2cdc::FRel *PgChangeRel(algo::strptr &buf) {
    u32 relid = u32(PgReadInt(buf, 4));
    x2cdc::FRel *ret = x2cdc::ind_rel_relid_Find(relid);
    if (ret == NULL) {
        x2cdc::Fail(tempstr() << "a change names relation oid " << relid << ", which the source never described");
    }
    return ret;
}

// Return why the source table NSP.RELNAME may not reach the stream, or empty when it may.
// The name heads each of the table's rows as ssim text, and the stream's control rows are
// x2 ctypes.  So a name that ssim would quote or that holds `:` would read back as other
// attributes, and a table in schema x2 would read back as a control row, such as the
// x2.CdcSrcpos row that confirms the source position.
static tempstr PgNameRefusal(algo::strptr nsp, algo::strptr relname) {
    tempstr name;
    name << nsp << "." << relname;
    tempstr ret;
    if (nsp == "x2") {
        ret << "table " << name << " is in schema x2, the namespace of x2cdc's own rows; move it to another schema or drop it from the publication";
    } else if (algo::PickSsimQuoteChar(name) != 0 || FindStr(name, ":") >= 0) {
        ret << "table " << name << " has a name an ssim row cannot carry unquoted; rename it or drop it from the publication";
    }
    return ret;
}

// A Relation message in BUF: the source's description of a table.  When the columns
// differ from what the stream last said, every old column row is deleted by name
// and the table is described again, so the stream's schema rows read as the
// source's current columns.  A row is keyed by its first attribute, so a table
// whose replica identity names no column ends the run, and so does a table with a
// column already named as its composite key.
static void PgRelation(algo::strptr buf) {
    u32 relid = u32(PgReadInt(buf, 4));
    algo::strptr nsp = PgReadStr(buf);
    algo::strptr relname = PgReadStr(buf);
    PgReadU8(buf);
    int ncol = int(PgReadInt(buf, 2));
    tempstr refusal(PgNameRefusal(nsp, relname));
    if (ch_N(refusal) > 0) {
        x2cdc::Fail(refusal);
    } else {
        x2cdc::FRel &rel = x2cdc::GetRel(tempstr() << nsp << "." << relname);
        bool same = rel.relid == relid && ncol == zd_col_N(rel);
        x2cdc::FCol *col = zd_col_First(rel);
        algo::strptr rest = buf;
        for (int i = 0; i < ncol; i++) {
            bool key = (PgReadU8(rest) & 1) != 0;
            algo::strptr name = PgReadStr(rest);
            u32 typoid = u32(PgReadInt(rest, 4));
            PgReadInt(rest, 4);
            same = same && col && col->name == name && col->typoid == typoid && col->key == key && col->rank == i;
            col = col ? rel_zd_col_Next(*col) : NULL;
        }
        if (!same) {
            while (x2cdc::FCol *old = zd_col_First(rel)) {
                x2cdc::PublishRow(x2::SsimVerb(x2_SsimVerb_del), PgColumnText(*old));
                x2cdc::col_Delete(*old);
            }
            x2cdc::SetRelid(rel, relid);
            for (int i = 0; i < ncol; i++) {
                x2cdc::FCol &newcol = x2cdc::col_Alloc();
                newcol.key = (PgReadU8(buf) & 1) != 0;
                newcol.name = PgReadStr(buf);
                newcol.typoid = u32(PgReadInt(buf, 4));
                PgReadInt(buf, 4);
                newcol.rank = i;
                newcol.column = tempstr() << rel.table << "/" << newcol.name;
                newcol.p_rel = &rel;
                vrfy_(col_XrefMaybe(newcol));
            }
        }
        rel.keyname = PgKeyName(rel);
        bool haskey = false;
        bool clash = false;
        ind_beg(x2cdc::rel_zd_col_curs, relcol, rel) {
            haskey = haskey || relcol.key;
            clash = clash || (ch_N(rel.keyname) > 0 && relcol.name == rel.keyname);
        }ind_end;
        if (!haskey) {
            x2cdc::Fail(tempstr() << "table " << rel.table << " has no replica identity, so its rows carry no key; give it a primary key or set REPLICA IDENTITY FULL on it");
        } else if (clash) {
            x2cdc::Fail(tempstr() << "table " << rel.table << " has a column named " << rel.keyname << ", the name its composite key takes in the stream");
        } else if (!same) {
            PgPublishSchema(rel);
        }
    }
}

// An Update message in BUF.  An old tuple, sent as the key alone ('K') or the whole
// old row ('O'), means the key may have changed.  A changed key deletes the old
// key's row and inserts the new one, since no row held the new key before.
// Otherwise the new row replaces the one under its key.
static void PgUpdate(algo::strptr buf) {
    x2cdc::FRel *rel = PgChangeRel(buf);
    u8 kind = rel ? PgReadU8(buf) : 0;
    if (kind == 'K' || kind == 'O') {
        PgReadTuple(buf, *rel);
        tempstr oldkey = PgRowText(*rel, true);
        kind = PgReadU8(buf);
        PgReadTuple(buf, *rel);
        bool moved = PgRowText(*rel, true) != oldkey;
        if (moved) {
            x2cdc::PublishRow(x2::SsimVerb(x2_SsimVerb_del), oldkey);
        }
        PgPublishRow(*rel, x2::SsimVerb(moved ? x2_SsimVerb_insert : x2_SsimVerb_replace));
    } else if (kind == 'N') {
        PgReadTuple(buf, *rel);
        PgPublishRow(*rel, x2::SsimVerb(x2_SsimVerb_replace));
    }
}

// Take one pgoutput message, BUF, into the stream.
static void PgMessage(algo::strptr buf) {
    u8 kind = PgReadU8(buf);
    x2cdc::FRel *rel = NULL;
    switch (kind) {
    case 'B': {
        PgReadInt(buf, 8);
        PgReadInt(buf, 8);
        x2cdc::_db.xid = u32(PgReadInt(buf, 4));
    } break;
    case 'C': {
        PgReadU8(buf);
        PgReadInt(buf, 8);
        x2::CdcSrcpos srcpos;
        srcpos.srcpos = x2cdc::_db.cmdline.slot;
        srcpos.lsn = PgReadInt(buf, 8);
        srcpos.xid = x2cdc::_db.xid;
        srcpos.time = algo::UnTime((i64(PgReadInt(buf, 8)) + pg_epoch_usec) * algo::UNTIME_PER_USEC);
        x2cdc::PublishSrcpos(srcpos);
    } break;
    case 'R': {
        PgRelation(buf);
    } break;
    case 'I': {
        rel = PgChangeRel(buf);
        if (rel && PgReadU8(buf) == 'N') {
            PgReadTuple(buf, *rel);
            PgPublishRow(*rel, x2::SsimVerb(x2_SsimVerb_insert));
        }
    } break;
    case 'U': {
        PgUpdate(buf);
    } break;
    case 'D': {
        rel = PgChangeRel(buf);
        if (rel) {
            PgReadU8(buf);
            PgReadTuple(buf, *rel);
            PgPublishRow(*rel, x2::SsimVerb(x2_SsimVerb_del));
        }
    } break;
    case 'T': {
        prerr("x2cdc.truncate"
              <<Keyval("xid",x2cdc::_db.xid)
              <<Keyval("comment","the source truncated a table; the stream does not carry truncation"));
    } break;
    default: {
        // origin, type and logical messages carry nothing the stream holds
    } break;
    }
}

// Take one CopyData payload, BUF, from the replication connection.  XLogData ('w')
// carries a pgoutput message behind its three positions; a keepalive ('k') may ask
// for the standby status at once.
static void PgCopyData(algo::strptr buf) {
    u8 kind = PgReadU8(buf);
    if (kind == 'w') {
        PgReadInt(buf, 8);
        PgReadInt(buf, 8);
        PgReadInt(buf, 8);
        PgMessage(buf);
    } else if (kind == 'k') {
        PgReadInt(buf, 8);
        PgReadInt(buf, 8);
        PgSendStatus(PgReadU8(buf) != 0);
    }
}

// Read everything waiting on the replication connection.  Bound as the socket's
// iohook, it reads until libpq has no whole message left, so no message waits for a
// wakeup that will not come.  The source ending the copy, or the connection
// failing, ends the run.
static void PgRead() {
    bool more = PQconsumeInput(PgConn()) == 1;
    if (!more) {
        x2cdc::Fail(tempstr() << "source connection failed: " << algo::Trimmed(PQerrorMessage(PgConn())));
    }
    while (more) {
        char *data = NULL;
        int n = PQgetCopyData(PgConn(), &data, 1);
        if (n > 0) {
            PgCopyData(algo::strptr(data, n));
        } else if (n < 0) {
            x2cdc::Fail(tempstr() << "the source ended replication: " << algo::Trimmed(PQerrorMessage(PgConn())));
        }
        if (data != NULL) {
            PQfreemem(data);
        }
        more = n > 0 && algo_lib::_db.exit_code == 0;
    }
}

// Connect to the source and start replication at LSN, the position the stream holds
// through; zero starts at the slot's confirmed position.  A missing slot is created.
void x2cdc::PgStart(u64 lsn) {
    tempstr conninfo;
    conninfo << ch_RestFrom(_db.cmdline.src, 3) << " replication=database";
    _db.pg = u64(PQconnectdb(Zeroterm(conninfo)));
    vrfy(PQstatus(PgConn()) == CONNECTION_OK, tempstr() << "x2cdc.pg_connect"
         << Keyval("err", algo::Trimmed(PQerrorMessage(PgConn()))));
    PGresult *slot = PgExec(tempstr() << "SELECT 1 FROM pg_catalog.pg_replication_slots WHERE slot_name = "
                            << PgLiteral(_db.cmdline.slot), PGRES_TUPLES_OK);
    bool have_slot = PQntuples(slot) > 0;
    PQclear(slot);
    if (!have_slot) {
        PQclear(PgExec(tempstr() << "CREATE_REPLICATION_SLOT " << PgIdent(_db.cmdline.slot)
                       << " LOGICAL pgoutput NOEXPORT_SNAPSHOT", PGRES_TUPLES_OK));
        prlog("x2cdc.create_slot"
              <<Keyval("slot",_db.cmdline.slot));
    }
    PQclear(PgExec(tempstr() << "START_REPLICATION SLOT " << PgIdent(_db.cmdline.slot)
                   << " LOGICAL " << PgLsnStr(lsn)
                   << " (proto_version '1', publication_names " << PgLiteral(PgIdent(_db.cmdline.publication)) << ")", PGRES_COPY_BOTH));
    PQsetnonblocking(PgConn(), 1);
    _db.pg_iohook.fildes = algo::Fildes(PQsocket(PgConn()));
    callback_Set0(_db.pg_iohook, PgRead);
    algo::IOEvtFlags flags;
    read_Set(flags, true);
    algo_lib::IohookAdd(_db.pg_iohook, flags);
    hook_Set0(_db.th_status, PgStatusTimer);
    algo_lib::ThInitRecur(_db.th_status, algo::ToSchedTime(1.0));
    if (!_db.cmdline.q) {
        prlog("x2cdc.start"
              <<Keyval("slot",_db.cmdline.slot)
              <<Keyval("lsn",PgLsnStr(lsn)));
    }
    PgRead();
}

// Close the replication connection, telling the source the final flushed
// position first.
void x2cdc::PgStop() {
    if (PgConn() != NULL) {
        PgSendStatus(false);
        algo_lib::IohookRemove(_db.pg_iohook);
        PQfinish(PgConn());
        _db.pg = 0;
    }
}
