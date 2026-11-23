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
// Target: samp_cdc (exe) -- Sample change-data reader: Postgres orders in, per-customer totals out as a change stream
// Exceptions: yes
// Source: cpp/samp_cdc/samp_cdc.cpp
//
// samp_cdc keeps the total that each customer has ordered, read from the change log of a
// shop database.  x2cdc copies the log of the orders table into a stream, one x2.SsimMsg per
// changed row and an x2.CdcSrcpos row ending each source transaction.  samp_cdc writes each
// customer's total and order count as a change stream in the same format, so a second
// Postgres database applies it with a stock CREATE SUBSCRIPTION, and RESP GET reads a
// customer's row by key.
// A source transaction is applied whole, at its srcpos row, and its rows are held until
// then.  Two srcpos rows stating one log position mean the rows between them are a
// transaction a crashed x2cdc left half written, and those rows are dropped.
// The state is the orders, each filed under its customer.  A total and count are computed
// from a customer's orders when its row is written, so an update that moves an order to
// another customer changes both rows and no running sum is kept.
// Every output record is a function of the input in stream order: an output transaction's
// position is the source srcpos row's input position and its commit time is the source's.
// The program runs as a native-api userproc with a checkpoint, like samp_geo.  A checkpoint
// can fall at any input record, even inside a source transaction, because the snapshot
// holds the held rows beside the orders; a restart applies the whole transaction at its
// srcpos row as an uninterrupted run does.

#include "include/algo.h"
#include "include/samp_cdc.h"
#include "include/lib_ams.h"
#include "include/lib_x2cli.h"

// Publish one output row, DATA with VERB, at the output's next position.
static void EmitRow(x2::SsimVerb verb, algo::strptr data) {
    algo::ByteAry &buf = samp_cdc::_db.rowbuf;
    ary_RemoveAll(buf);
    x2::SsimMsg_FmtAlloc(ary_GetAlloc(buf), verb, data);
    lib_x2cli::CkptEmit(samp_cdc::_db.c_out, (ams::MsgHeader*)buf.ary_elems);
}

// Publish the schema row of column NAME of table public.custtotal, of source type TYPOID,
// the table's key when KEY, at RANK.
static void EmitColumn(algo::strptr name, u32 typoid, bool key, i32 rank) {
    x2::CdcColumn column;
    column.column = tempstr() << "public.custtotal/" << name;
    column.typoid = typoid;
    column.key = key;
    column.rank = rank;
    EmitRow(x2::SsimVerb(x2_SsimVerb_replace), tempstr() << column);
}

// Publish the schema of public.custtotal once, ahead of the first customer row.  The type
// oids are Postgres's text (25), int8 (20) and int4 (23).
static void EmitSchema() {
    if (!samp_cdc::_db.progress.schema) {
        x2::CdcTable table;
        table.table = "public.custtotal";
        EmitRow(x2::SsimVerb(x2_SsimVerb_replace), tempstr() << table);
        EmitColumn("customer", 25, true, 0);
        EmitColumn("total", 20, false, 1);
        EmitColumn("norder", 23, false, 2);
        samp_cdc::_db.progress.schema = true;
    }
}

// Return the customer NAME, created on first sight, marked touched by the source
// transaction being applied.
static samp_cdc::FCustomer &TouchCustomer(algo::strptr name) {
    samp_cdc::FCustomer &customer = samp_cdc::ind_customer_GetOrCreate(name);
    samp_cdc::zd_dirty_Insert(customer);
    return customer;
}

// Create the order ROW describes, filed under its customer, which is created on
// first sight, and return it.
static samp_cdc::FOrder &AddOrder(samp_cdc::Order &row) {
    samp_cdc::FOrder &order = samp_cdc::order_Alloc();
    order_CopyIn(order, row);
    order.p_customer = &samp_cdc::ind_customer_GetOrCreate(row.customer);
    vrfy_(samp_cdc::order_XrefMaybe(order));
    return order;
}

// Apply one row of the orders table, DATA with VERB.  The row's first attribute is its key;
// an insert and a replace carry the customer and amount, and a del the key alone.  The
// order's old and new customers are both touched, since an update may move an order.  A row
// whose amount is not an integer is reported and changes nothing.
static void ApplyRow(x2::SsimVerb verb, algo::strptr data) {
    algo::Tuple tuple;
    algo::Tuple_ReadStrptrMaybe(tuple, data);
    algo::Attr *key = attrs_Find(tuple, 0);
    bool del = verb == x2_SsimVerb_del;
    samp_cdc::Order row;
    bool ok = key != NULL;
    if (ok && !del) {
        ok = i64_ReadStrptrMaybe(row.amount, algo::attr_GetString(tuple, "amount"));
    }
    samp_cdc::FOrder *old = ok ? samp_cdc::ind_order_Find(key->value) : NULL;
    if (!ok) {
        prerr("samp_cdc.badrow" << Keyval("data", data) << Keyval("comment", "no key, or an amount that is not an integer"));
    }
    if (old) {
        TouchCustomer(old->customer);
        samp_cdc::order_Delete(*old);
    }
    if (ok && !del) {
        row.id = key->value;
        row.customer = algo::attr_GetString(tuple, "customer");
        samp_cdc::zd_dirty_Insert(*AddOrder(row).p_customer);
    }
}

// Write the row of every customer the source transaction touched, then a srcpos row that
// ends the output transaction.  POS is the source srcpos row's input position and TIME its
// commit time.
//
// A customer's first row is an insert and every later one a replace, since a Postgres
// subscriber applies a replace as an UPDATE and skips it for a row it does not hold.  The
// output srcpos states POS plus one, so the log position rises with every source
// transaction and repeats across a restart.
static void EmitTxn(u64 pos, algo::UnTime time) {
    EmitSchema();
    while (samp_cdc::FCustomer *customer = samp_cdc::zd_dirty_First()) {
        i64 total = 0;
        ind_beg(samp_cdc::customer_zd_order_curs, order, *customer) {
            total += order.amount;
        }ind_end;
        tempstr data;
        data << "public.custtotal"
             << Keyval("customer", customer->customer)
             << Keyval("total", total)
             << Keyval("norder", samp_cdc::zd_order_N(*customer));
        EmitRow(x2::SsimVerb(customer->emitted ? x2_SsimVerb_replace : x2_SsimVerb_insert), data);
        customer->emitted = true;
        samp_cdc::zd_dirty_RemoveFirst();
    }
    x2::CdcSrcpos srcpos;
    srcpos.srcpos = "samp_cdc";
    srcpos.lsn = pos + 1;
    srcpos.xid = u32(pos);
    srcpos.time = time;
    EmitRow(x2::SsimVerb(x2_SsimVerb_replace), tempstr() << srcpos);
}

// End the source transaction that SRCPOS closes, at input position POS.  A srcpos past the
// last one applies the held rows in order and writes what they changed.  A srcpos at or
// below it closes a transaction a crashed x2cdc left half written, and its rows are dropped.
static void EndTxn(x2::CdcSrcpos &srcpos, u64 pos) {
    bool apply = srcpos.lsn > samp_cdc::_db.progress.lsn;
    while (samp_cdc::FPending *row = samp_cdc::zd_pending_First()) {
        if (apply) {
            ApplyRow(row->verb, row->data);
        }
        samp_cdc::pending_Delete(*row);
    }
    if (apply) {
        samp_cdc::_db.progress.lsn = srcpos.lsn;
    }
    if (!samp_cdc::zd_dirty_EmptyQ()) {
        EmitTxn(pos, srcpos.time);
    }
}

// h_ckpt_input hook: read one record MSG of the change stream.  A row of the orders table is
// held until a srcpos row ends its transaction.  Schema rows, rows of other tables and
// non-row records write nothing.
//
// A checkpoint every ckpt_every records is counted by the checkpoint library's input
// position, so it falls at the same record in every run, even inside a transaction.
static void CkptInputCb(samp_cdc::FDb &db, ams::MsgHeader &msg) {
    x2::SsimMsg *row = x2::SsimMsg_Castdown(msg);
    algo::strptr data = row ? x2::data_Getary(*row) : algo::strptr();
    x2::CdcSrcpos srcpos;
    u64 pos = lib_x2cli::_db.c_ckpt->c_cur->resume.value;
    if (row && StartsWithQ(data, "x2.CdcSrcpos ") && x2::CdcSrcpos_ReadStrptrMaybe(srcpos, data)) {
        EndTxn(srcpos, pos - 1);
    } else if (row && algo::Pathcomp(data, " LL") == db.cmdline.table) {
        samp_cdc::FPending &pending = samp_cdc::pending_Alloc();
        pending.verb = row->verb;
        pending.data = data;
        vrfy_(samp_cdc::pending_XrefMaybe(pending));
    }
    u32 every = db.cmdline.ckpt_every;
    if (every > 0 && pos % every == 0) {
        lib_x2cli::CkptNow();
    }
}

// h_ckpt_state hook: restore one snapshot record MSG, an x2.RawMsg holding a tuple: the
// progress, a customer, an order, or a held row of the transaction in flight.  Customers
// precede orders so an order finds its customer, and held rows come in stream order.
static void CkptStateCb(samp_cdc::FDb &, ams::MsgHeader &msg) {
    x2::RawMsg *rec = x2::RawMsg_Castdown(msg);
    algo::strptr text = rec ? algo::memptr_ToStrptr(x2::data_Getary(*rec)) : algo::strptr();
    samp_cdc::Progress progress;
    samp_cdc::Customer customer;
    samp_cdc::Order row;
    samp_cdc::Pending held;
    if (rec && samp_cdc::Progress_ReadStrptrMaybe(progress, text)) {
        samp_cdc::_db.progress = progress;
    } else if (rec && samp_cdc::Customer_ReadStrptrMaybe(customer, text)) {
        samp_cdc::FCustomer &fcustomer = samp_cdc::ind_customer_GetOrCreate(customer.customer);
        customer_CopyIn(fcustomer, customer);
    } else if (rec && samp_cdc::Order_ReadStrptrMaybe(row, text)) {
        AddOrder(row);
    } else if (rec && samp_cdc::Pending_ReadStrptrMaybe(held, text)) {
        samp_cdc::FPending &pending = samp_cdc::pending_Alloc();
        pending_CopyIn(pending, held);
        vrfy_(samp_cdc::pending_XrefMaybe(pending));
    }
}

// Publish TEXT, a tuple, as one x2.RawMsg record of the snapshot being written.
static void PublishSnapText(algo::strptr text) {
    algo::ByteAry rec;
    x2::RawMsg_FmtAlloc(ary_GetAlloc(rec), algo::strptr_ToMemptr(text));
    lib_x2cli::CkptPublishSnap((ams::MsgHeader*)rec.ary_elems);
}

// h_ckpt_snap hook: write the progress, every customer, every customer's orders, then the
// held rows of the transaction being read, in stream order.
static void SnapCb(samp_cdc::FDb &, lib_x2cli::FCkptstream &) {
    PublishSnapText(tempstr() << samp_cdc::_db.progress);
    ind_beg(samp_cdc::_db_customer_curs, customer, samp_cdc::_db) {
        samp_cdc::Customer row;
        customer_CopyOut(customer, row);
        PublishSnapText(tempstr() << row);
    }ind_end;
    ind_beg(samp_cdc::_db_customer_curs, customer, samp_cdc::_db) {
        ind_beg(samp_cdc::customer_zd_order_curs, order, customer) {
            samp_cdc::Order row;
            order_CopyOut(order, row);
            PublishSnapText(tempstr() << row);
        }ind_end;
    }ind_end;
    ind_beg(samp_cdc::_db_zd_pending_curs, pending, samp_cdc::_db) {
        samp_cdc::Pending held;
        pending_CopyOut(pending, held);
        PublishSnapText(tempstr() << held);
    }ind_end;
    prlog("samp_cdc.ckpt" << Keyval("ncustomer", samp_cdc::customer_N()) << Keyval("npending", samp_cdc::zd_pending_N()));
}

// h_auth_ok hook: resume, which for a checkpointed client is one call.
static void AuthOkCb() {
    lib_x2cli::CkptBegin();
}

// Userproc entry point: declare the reader's streams, bring up the native-api client, and
// let MainLoop drive the checkpoint sequence until killed.
void samp_cdc::Main() {
    command::samp_cdc &cmd = _db.cmdline;
    lib_x2cli::Init();
    lib_x2cli::_db.cmdline.procname = "samp_cdc";
    lib_x2cli::CkptInit(cmd.cut, cmd.snap);
    samp_cdc::_db.c_out = ch_N(cmd.out) > 0 ? &lib_x2cli::CkptAddOutput(cmd.out) : NULL;
    lib_x2cli::CkptAddInput(cmd.in);
    lib_x2cli::h_ckpt_state_Set2(_db, CkptStateCb);
    lib_x2cli::h_ckpt_input_Set2(_db, CkptInputCb);
    lib_x2cli::h_ckpt_snap_Set2(_db, SnapCb);
    lib_x2cli::h_auth_ok_Set0(AuthOkCb);
    lib_x2cli::BeginConnect(cmd.proc);
    lib_ams::MetricStdEnable(&_db.trace, tempstr() << _db.trace);
    lib_ams::TracefldToMetric(&lib_x2cli::_db.trace, tempstr() << lib_x2cli::_db.trace);
    samp_cdc::MainLoop();
}
